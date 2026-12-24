#include "pch.h"
#include "FormLookup.h"
#include "SingleActionRevolver.h"
#include "SingleActionRevolverRules.h"

#include <RE/B/BSAnimationGraphEvent.h>
#include <RE/B/BSAnimationGraphManager.h>
#include <RE/E/EquippedWeaponData.h>
#include <RE/M/MiddleHighProcessData.h>

#include <atomic>
#include <optional>
#include <string_view>

namespace b21tfa::singleaction {
namespace {
using Notify = bool (*)(RE::IAnimationGraphManagerHolder*, const RE::BSFixedString&);
using Process = RE::BSEventNotifyControl (*)(RE::BSAnimationGraphManager*,
    const RE::BSAnimationGraphEvent&, RE::BSTEventSource<RE::BSAnimationGraphEvent>*);
using ReloadComplete = bool (*)(void*, RE::Actor*, const RE::BSFixedString&);
Notify originalNotify{};
Process originalProcess{};
ReloadComplete originalReloadComplete{};
RE::TESObjectWEAP* revolver{};
RE::TESObjectWEAP* pumpShotgun{};
std::atomic<Cycle> cycle{Cycle::Ready};
std::atomic_uint32_t generation{};

bool IsEvent(const RE::BSFixedString& event, const char* name)
{
    return _stricmp(event.c_str(), name) == 0;
}

RE::TESObjectWEAP* SequentialWeapon(RE::PlayerCharacter* player)
{
    if (!player) return nullptr;
    RE::BGSObjectInstance equipped{nullptr, nullptr};
    player->GetEquippedItem(&equipped, RE::BGSEquipIndex{0});
    if (revolver && equipped.object == revolver) return revolver;
    if (pumpShotgun && equipped.object == pumpShotgun) return pumpShotgun;
    return nullptr;
}

struct Ammo {
    std::uint32_t loaded;
    RE::TESAmmo* type;
};

std::optional<Ammo> CurrentAmmo(RE::PlayerCharacter* player, RE::TESObjectWEAP* weapon)
{
    auto* process = player->currentProcess;
    auto* middle = process ? process->middleHigh : nullptr;
    if (!middle) return std::nullopt;
    const RE::BSAutoLock lock{middle->equippedItemsLock};
    for (const auto& item : middle->equippedItems) {
        if (item.equipIndex.index == 0 && item.item.object == weapon && item.data) {
            const auto* data = static_cast<const RE::EquippedWeaponData*>(item.data.get());
            return Ammo{data->ammoCount, data->ammo};
        }
    }
    return std::nullopt;
}

void QueueEvent(RE::TESObjectWEAP* weapon, const char* event, Cycle expected)
{
    const auto ticket = generation.load();
    F4SE::GetTaskInterface()->AddTask([ticket, weapon, event, expected] {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (ticket != generation || cycle != expected || SequentialWeapon(player) != weapon) return;
        auto* holder = static_cast<RE::IAnimationGraphManagerHolder*>(player);
        const bool accepted = holder->NotifyAnimationGraphImpl(RE::BSFixedString(event));
        spdlog::debug("SINGLE_ACTION event={} accepted={}", event, accepted);
        if (!accepted) {
            ++generation;
            cycle = Cycle::Ready;
            spdlog::warn("SINGLE_ACTION graph rejected {}", event);
        }
    });
}

bool NotifyHook(RE::IAnimationGraphManagerHolder* holder, const RE::BSFixedString& event)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (holder != static_cast<RE::IAnimationGraphManagerHolder*>(player))
        return originalNotify(holder, event);
    const std::string_view name{event.c_str()};
    if (IsEvent(event, "Unequip") || IsEvent(event, "weaponSheathe") ||
        IsEvent(event, "g_weapForceEquipInstant") || IsEvent(event, "weapEquip") ||
        name.ends_with("_weapEquip")) {
        BeforeLoad();
    }
    auto* weapon = SequentialWeapon(player);
    if (!weapon) return originalNotify(holder, event);
    const bool singleAction = weapon == revolver;
    if (IsEvent(event, "attackStart") && BlocksAttack(singleAction, cycle.load())) return true;
    const auto previous = cycle.load();
    if (IsEvent(event, "attackStart")) {
        if (previous == Cycle::Reload) ++generation;
        const auto ammo = CurrentAmmo(player, weapon);
        cycle = singleAction && ammo && ammo->loaded ? Cycle::Fired : Cycle::Ready;
    } else if (singleAction && IsEvent(event, "boltChargeStart")) {
        cycle = Cycle::Hammer;
    } else if (IsEvent(event, "reloadStart")) {
        ++generation;
        cycle = Cycle::Reload;
    }
    const bool accepted = originalNotify(holder, event);
    if (!accepted) cycle = previous;
    return accepted;
}

RE::BSEventNotifyControl ProcessHook(RE::BSAnimationGraphManager* manager,
    const RE::BSAnimationGraphEvent& event, RE::BSTEventSource<RE::BSAnimationGraphEvent>* source)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* weapon = event.holderID == reinterpret_cast<std::uintptr_t>(player) ? SequentialWeapon(player) : nullptr;
    const bool ours = weapon != nullptr;
    if (ours && weapon == revolver && IsEvent(event.tag, "weaponFire") && cycle == Cycle::Ready)
        cycle = Cycle::Fired;
    const auto result = originalProcess(manager, event, source);
    if (ours) {
        // The graph's initiate interval delays cocking; its internal trigger need not reach native sinks.
        if (RequestsHammer(weapon == revolver, cycle.load(), event.tag.c_str())) {
            QueueEvent(weapon, "boltChargeStart", Cycle::Fired);
        } else if (IsEvent(event.tag, "reloadEnd")) {
            ++generation;
            cycle = Cycle::Ready;
        }
    }
    return result;
}

bool ReloadCompleteHook(void* handler, RE::Actor* actor, const RE::BSFixedString& payload)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* weapon = actor == player ? SequentialWeapon(player) : nullptr;
    if (!weapon || (payload.length() && payload != "0"))
        return originalReloadComplete(handler, actor, payload);
    RE::BGSObjectInstance equipped{nullptr, nullptr};
    player->GetEquippedItem(&equipped, RE::BGSEquipIndex{0});
    auto* instance = equipped.instanceData ?
        static_cast<RE::TESObjectWEAP::InstanceData*>(equipped.instanceData.get()) : &weapon->weaponData;
    const auto before = CurrentAmmo(player, weapon);
    if (!before || !before->type || !instance->ammoCapacity)
        return originalReloadComplete(handler, actor, payload);
    const auto capacity = instance->ammoCapacity;
    // The native refill retains ammo/perk bookkeeping; its capacity limits this marker to one round.
    instance->ammoCapacity = ShellCapacity(before->loaded, capacity);
    const bool result = originalReloadComplete(handler, actor, payload);
    instance->ammoCapacity = capacity;
    const auto after = CurrentAmmo(player, weapon);
    std::uint32_t totalAmmo{};
    if (after && player->GetItemCount(totalAmmo, before->type, false) &&
        ContinueReload(before->loaded, after->loaded, capacity, totalAmmo) && cycle == Cycle::Reload) {
        QueueEvent(weapon, "reloadSequentialStart", Cycle::Reload);
    }
    spdlog::debug("SINGLE_ACTION shell loaded={} capacity={}", after ? after->loaded : 0, capacity);
    return result;
}
}

void BeforeLoad()
{
    ++generation;
    cycle = Cycle::Ready;
}

void OnGameLoaded()
{
    BeforeLoad();
    revolver = forms::LookupForm<RE::TESObjectWEAP>(0x1C7A69, "SeventySix.esm");
    pumpShotgun = forms::LookupForm<RE::TESObjectWEAP>(0x12DBB3, "SeventySix.esm");
    if (originalNotify || (!revolver && !pumpShotgun)) return;
    auto* player = RE::PlayerCharacter::GetSingleton();
    RE::BSTSmartPointer<RE::BSAnimationGraphManager> manager;
    if (!player || !player->GetAnimationGraphManagerImpl(manager) || !manager) return;
    auto* holder = static_cast<RE::IAnimationGraphManagerHolder*>(player);
    auto* table = *reinterpret_cast<std::uintptr_t**>(holder);
    originalNotify = reinterpret_cast<Notify>(table[1]);
    REL::WriteSafeData(reinterpret_cast<std::uintptr_t>(&table[1]), reinterpret_cast<std::uintptr_t>(NotifyHook));
    table = *reinterpret_cast<std::uintptr_t**>(manager.get());
    originalProcess = reinterpret_cast<Process>(table[1]);
    REL::WriteSafeData(reinterpret_cast<std::uintptr_t>(&table[1]), reinterpret_cast<std::uintptr_t>(ProcessHook));
    table = REL::Relocation<std::uintptr_t*>{RE::VTABLE::ReloadCompleteHandler[0]}.get();
    originalReloadComplete = reinterpret_cast<ReloadComplete>(table[1]);
    REL::WriteSafeData(reinterpret_cast<std::uintptr_t>(&table[1]), reinterpret_cast<std::uintptr_t>(ReloadCompleteHook));
    spdlog::info("SINGLE_ACTION installed weapon={:08X} pump={:08X}",
        revolver ? revolver->GetFormID() : 0, pumpShotgun ? pumpShotgun->GetFormID() : 0);
}
}
