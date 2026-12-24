#pragma once
#include <cstdint>
#include <unordered_map>

namespace b21tfa::legendarycrafting::LooseModReturn {
    // Replacing or removing a legendary effect at a workbench makes the engine hand its loose mod
    // item back, and an item in the inventory re-attaches for free. That return is meant to
    // be a gamble whose odds depend on the effect's slot: this sink watches a watched item
    // arriving in the player's inventory from nowhere while a workbench menu is open and, with
    // probability 1 - [Legendary] iReturnChance<slot>, takes it away again on the next frame.
    // Items looted, bought or moved from a container come with an old container and are never
    // touched.
    //
    // Call once, at kGameDataReady.
    void Install();

    // The items to gamble on, FormID -> slot: SeventySix's shards and the Tales pool items, never
    // another mod's loose mods. game::LooseModPool calls this after every assignment.
    void Watch(std::unordered_map<std::uint32_t, int> itemSlots);
}
