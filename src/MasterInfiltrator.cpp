#include "pch.h"
#include "MasterInfiltrator.h"
#include "MasterInfiltratorRules.h"
#include "fusionframework/Hooks.h"
#include <atomic>
#include <utility>

namespace b21tfa::infiltrator {
namespace {

using GateFn = bool (*)(RE::LOCK_LEVEL);
using ForceChanceFn = float (*)(float, std::int32_t);
using TryUnlockFn = bool (*)(RE::PlayerCharacter*, RE::TESObjectREFR*, bool);
using TerminalActivateFn = bool (*)(RE::BGSTerminal*, RE::TESObjectREFR*, RE::TESObjectREFR*, RE::TESBoundObject*, std::int32_t);
GateFn originalLockGate{};
GateFn originalHackGate{};
ForceChanceFn originalForceChance{};
TryUnlockFn originalTryUnlock{};
TerminalActivateFn originalTerminalActivate{};
std::atomic_uint8_t rank{};
std::atomic_uint8_t cardLock{}, cardHack{};
thread_local bool forcingUnlock{};
thread_local RE::TESObjectREFR* activatingTerminal{};

// FO4 never reads FO76's auto-hack entry point (0x5C). Finish the hack the way HackingGame::MakeSelection's
// success path does; TerminalMenu then re-reads the lock and opens the list instead of the minigame.
void AutoHack(RE::TESObjectREFR& terminal, std::int32_t tier)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* lock = terminal.GetLock();
    if (!player || !lock) return;
    const auto difficulty = static_cast<RE::DifficultyLevel>(tier + 1);
    player->RewardExperience(RE::GamePlayFormulas::GetExperienceReward(
        RE::GamePlayFormulas::ExperienceActivity::kHackComputer, difficulty, -1.0f), false, nullptr, nullptr);
    lock->SetLocked(false);
    terminal.AddLockChange();
    if (auto* stories = RE::BGSStoryEventManager::GetSingleton()) stories->AddEvent(RE::BGSHackTerminal{&terminal, 1});
    if (auto* hacked = RE::TerminalHacked::GetEventSource()) hacked->Notify({terminal.GetHandle()});
}

// Perk-entry SetValue cannot grant these gates: FO4 applies entries highest priority first and the
// Player's hidden PlayerPerk resets both gates to 0 at priority 1-2.
bool LockGate(RE::LOCK_LEVEL level)
{
    const auto tier = static_cast<std::int32_t>(level);
    return (tier >= 0 && tier <= cardLock.load()) || GrantsGate(rank, tier) || originalLockGate(level);
}

// BGSTerminal::Activate is this gate's only caller, and only for a locked terminal the player can still hack.
bool HackGate(RE::LOCK_LEVEL level)
{
    const auto tier = static_cast<std::int32_t>(level);
    if (auto* terminal = std::exchange(activatingTerminal, nullptr); terminal && AutoUnlocks(rank, tier)) {
        AutoHack(*terminal, tier);
        return true;
    }
    return (tier >= 0 && tier <= cardHack.load()) || GrantsGate(rank, tier) || originalHackGate(level);
}

bool TerminalActivate(RE::BGSTerminal* terminal, RE::TESObjectREFR* target, RE::TESObjectREFR* activator,
    RE::TESBoundObject* object, std::int32_t count)
{
    const auto previous = std::exchange(activatingTerminal,
        activator && activator == RE::PlayerCharacter::GetSingleton() ? target : nullptr);
    const bool result = originalTerminalActivate(terminal, target, activator, object, count);
    activatingTerminal = previous;
    return result;
}

float ForceChance(float perception, std::int32_t lockLevel)
{
    return forcingUnlock ? 2.0f : originalForceChance(perception, lockLevel);
}

// Doors and containers always pass autoUnlock=false, leaving the engine's auto-unlock branch unused.
bool TryUnlock(RE::PlayerCharacter* player, RE::TESObjectREFR* target, bool autoUnlock)
{
    if (!autoUnlock && target && rank) {
        if (auto* lock = target->GetLock();
            lock && AutoUnlocks(rank, static_cast<std::int32_t>(lock->GetLockLevel(target)))) {
            forcingUnlock = true;
            const auto result = originalTryUnlock(player, target, true);
            forcingUnlock = false;
            return result;
        }
    }
    return originalTryUnlock(player, target, autoUnlock);
}

template <class T>
bool Hook(REL::VariantID id, void* detour, T& original)
{
    return fusionframework::hooks::Install({id, detour, reinterpret_cast<void**>(&original)}, "master infiltrator");
}

}

bool Install()
{
    if (originalTryUnlock) return true;
    const bool ok = Hook(RE::ID::GamePlayFormulas::CanPickLockGateCheck, reinterpret_cast<void*>(&LockGate), originalLockGate) &&
        Hook(RE::ID::GamePlayFormulas::CanHackGateCheck, reinterpret_cast<void*>(&HackGate), originalHackGate) &&
        Hook(RE::ID::GamePlayFormulas::GetForceLockChance, reinterpret_cast<void*>(&ForceChance), originalForceChance) &&
        Hook(RE::ID::PlayerCharacter::TryUnlockObject, reinterpret_cast<void*>(&TryUnlock), originalTryUnlock);
    if (!ok) spdlog::error("legendary perks: Master Infiltrator lock hooks failed to install");
    else if (!originalTerminalActivate) {
        REL::Relocation<std::uintptr_t> terminals{RE::VTABLE::BGSTerminal[0]};
        originalTerminalActivate = reinterpret_cast<TerminalActivateFn>(terminals.write_vfunc(0x40, &TerminalActivate));
    }
    return ok;
}

void SetRank(std::uint8_t value) { rank = value; }
void SetCardTiers(std::uint8_t lock, std::uint8_t hack) { cardLock = lock; cardHack = hack; }

}
