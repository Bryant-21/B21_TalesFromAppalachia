#include "pch.h"
#include "QuestNotifications.h"
#include "GameIDs.h"

#include <RE/X/XPChangeData.h>
#include <REL/Trampoline.h>
#include <cstring>

namespace b21tfa::questnotifications {
namespace {
struct Notification {
    std::byte titleAndObjectives[0x38];
    RE::TESQuest* quest;
    std::byte timing[0x18];
    RE::XPChangeData xp;
    bool hasXP;
};
static_assert(offsetof(Notification, xp) == 0x58);
static_assert(offsetof(Notification, hasXP) == 0x68);

using Ready = bool (*)(void*, const RE::XPChangeData&);
using Sync = void (*)(void*, const RE::XPChangeData&, std::uint32_t);
using Display = void (*)(RE::TESQuest&, const RE::XPChangeData&);
Ready originalReady{};
Sync originalSync{};
Display originalDisplay{};
REL::Trampoline trampoline{"B21_QuestNotifications"};

void DisplayCompletion(RE::TESQuest& quest, const RE::XPChangeData& xp)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    // The engine passes the cached value even when the optional XP result is empty.
    const RE::XPChangeData noXP{};
    originalDisplay(quest, player && !player->syncedXPChange.has_value() ? noXP : xp);
}

bool CompletionReady(void* model, const RE::XPChangeData& xp)
{
    // RewardPlayerXP emits nothing for zero XP, so the HUD cannot await a pair.
    return xp.experiencePointsAdded == 0.0F || originalReady(model, xp);
}

void SyncCompletion(void* model, const RE::XPChangeData& xp, std::uint32_t delay)
{
    if (xp.experiencePointsAdded != 0.0F) {
        originalSync(model, xp, delay);
        return;
    }
    auto* entry = *reinterpret_cast<Notification**>(static_cast<std::byte*>(model) + 0x98);
    // The expiry path also waits for XP when this optional payload is present.
    entry->hasXP = false;
    spdlog::info("quest notification: zero-XP completion released quest={:08X}",
        entry->quest ? entry->quest->GetFormID() : 0);
}

bool Calls(std::uintptr_t site, std::uintptr_t target)
{
    std::int32_t displacement{};
    std::memcpy(&displacement, reinterpret_cast<const void*>(site + 1), sizeof(displacement));
    return *reinterpret_cast<const std::uint8_t*>(site) == 0xE8 && site + 5 + displacement == target;
}
}

void Install()
{
    if (originalReady) return;
    REL::Relocation<std::uintptr_t> completed{ids::QuestNotifications::UpdateCompleted};
    REL::Relocation<std::uintptr_t> ready{ids::QuestNotifications::ExperienceReady};
    REL::Relocation<std::uintptr_t> sync{ids::QuestNotifications::SyncExperience};
    REL::Relocation<std::uintptr_t> onCompleted{ids::QuestNotifications::OnQuestCompleted};
    REL::Relocation<std::uintptr_t> display{ids::QuestNotifications::DisplayCompleted};
    const bool og = REX::FModule::IsRuntimeOG();
    const auto readyCall = completed.address() + (og ? 0x194 : 0x15C);
    const auto syncCall = completed.address() + (og ? 0x230 : 0x1F8);
    const auto displayCall = onCompleted.address() + (og ? 0x66 : 0x61);
    if (!Calls(readyCall, ready.address()) || !Calls(syncCall, sync.address()) ||
        !Calls(displayCall, display.address())) {
        spdlog::error("quest notification repair skipped: completion XP calls differ from the verified runtime");
        return;
    }
    trampoline.create(64);
    originalReady = reinterpret_cast<Ready>(trampoline.write_call<5>(readyCall, &CompletionReady));
    originalSync = reinterpret_cast<Sync>(trampoline.write_call<5>(syncCall, &SyncCompletion));
    originalDisplay = reinterpret_cast<Display>(trampoline.write_call<5>(displayCall, &DisplayCompletion));
    spdlog::info("quest notification: zero-XP completion repair installed");
}
}
