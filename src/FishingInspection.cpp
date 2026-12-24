#include "pch.h"
#include "FishingInspection.h"
#include "GameIDs.h"

#include <RE/B/BGSInventoryInterface.h>
#include <RE/I/InventoryInterface.h>

namespace b21tfa::fishing {

bool InspectCatch(RE::PlayerCharacter& player, RE::TESBoundObject& reward)
{
    auto* inventory = player.inventoryList;
    if (!inventory || !RE::BGSInventoryInterface::GetSingleton()) return false;
    RE::InventoryInterface::Handle handle{0xFFFFFFFF};
    std::uint32_t stackID{};
    {
        RE::BSAutoReadLock lock{inventory->rwLock};
        for (std::uint32_t index = 0; index < inventory->data.size(); ++index) {
            const auto& item = inventory->data[index];
            if (item.object != &reward) continue;
            auto* stack = item.stackData.get();
            for (; stack && !stack->count; stack = stack->nextStack.get()) ++stackID;
            if (!stack) return false;
            // Both engine entry points dereference the owner handle; pass its address explicitly.
            using Construct = void (*)(RE::InventoryInterface::Handle*, const RE::ObjectRefHandle&, std::uint32_t);
            static REL::Relocation<Construct> construct{ids::FishingInspection::ConstructHandle};
            construct(&handle, player.GetHandle(), index);
            break;
        }
    }
    if (handle.id == 0xFFFFFFFF) return false;
    using Show = void (*)(const RE::ObjectRefHandle&, const RE::InventoryInterface::Handle&, std::uint32_t,
                         bool, bool, bool);
    using Release = void (*)(RE::InventoryInterface::Handle*);
    static REL::Relocation<Show> show{ids::FishingInspection::ShowInspectMenu};
    static REL::Relocation<Release> release{ids::FishingInspection::ReleaseHandle};
    show(player.GetHandle(), handle, stackID, true, false, false);
    // CommonLib's empty Handle destructor does not release the engine's inventory agent.
    release(&handle);
    return true;
}

}
