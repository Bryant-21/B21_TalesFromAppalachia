#include "pch.h"
#include "HudProvider/Adapters.h"
#include "TalesSettings.h"
#include "HudProvider/Provider.h"
#include "fusionhud/Provider.h"

#include <atomic>
#include <mutex>
#include <string>

namespace b21tfa::fusionhudprovider {
namespace {
std::mutex mutex;
std::string iconKey;
std::atomic_uint64_t revision{};

// The icon follows the equipped stack's mods; re-read when the player's inventory or a closing menu may have changed it.
class Watch final : public RE::BSTEventSink<RE::TESContainerChangedEvent>, public RE::BSTEventSink<RE::MenuOpenCloseEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESContainerChangedEvent& event, RE::BSTEventSource<RE::TESContainerChangedEvent>*) override
    {
        const auto* player = RE::PlayerCharacter::GetSingleton();
        if (player && (event.oldContainerFormID == player->formID || event.newContainerFormID == player->formID)) ++revision;
        return RE::BSEventNotifyControl::kContinue;
    }
    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
    {
        if (!event.opening) ++revision;
        return RE::BSEventNotifyControl::kContinue;
    }
};
Watch watch;

// The extra data of the player's one equipped stack of `equipped`, or null.
RE::BSTSmartPointer<RE::ExtraDataList> EquippedExtra(RE::Actor& actor, const RE::BGSObjectInstance& equipped)
{
    RE::BSTSmartPointer<RE::ExtraDataList> found;
    if (!actor.inventoryList) return found;
    RE::BSAutoReadLock lock{actor.inventoryList->rwLock};
    for (auto& item : actor.inventoryList->data) {
        if (item.object != equipped.object) continue;
        std::uint32_t index{};
        for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get(), ++index)
            if (stack->count && stack->IsEquipped() && item.GetInstanceData(index) == equipped.instanceData.get()) found = stack->extra;
    }
    return found;
}
}

void WeaponInstall()
{
    if (auto* source = RE::TESContainerChangedEvent::GetEventSource()) source->RegisterSink(&watch);
    if (auto* ui = RE::UI::GetSingleton()) ui->RegisterSink<RE::MenuOpenCloseEvent>(&watch);
}

// Sample thread. Re-reads only when the revision or the equipped instance moved.
void WeaponInfo(FUSIONHUD_Weapon* out)
{
    static std::uint64_t seenRevision = ~std::uint64_t{};
    static RE::TESForm* previousObject{};
    static RE::TBO_InstanceData* previousInstance{};
    static bool previousDynamic{};
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return;
    RE::BGSObjectInstance equipped{nullptr, nullptr};
    player->GetEquippedItem(&equipped, RE::BGSEquipIndex{0});
    const bool dynamic = settings::Load().GetBool("Menus", "bDynamicWeaponIcons", true);
    const auto current = revision.load();
    std::scoped_lock lock(mutex);
    if (current != seenRevision || equipped.object != previousObject || equipped.instanceData.get() != previousInstance ||
        dynamic != previousDynamic) {
        seenRevision = current;
        previousObject = equipped.object;
        previousInstance = equipped.instanceData.get();
        previousDynamic = dynamic;
        iconKey.clear();
        auto* weapon = equipped.object ? equipped.object->As<RE::TESObjectWEAP>() : nullptr;
        if (dynamic && weapon) iconKey = ItemIconKey(*weapon, EquippedExtra(*player, equipped).get());
    }
    if (!iconKey.empty()) {
        thread_local std::string key;
        key = iconKey;
        out->iconKey = key.c_str();
        out->set |= FUSIONHUD_WEAPON_ICON;
    }
}

}
