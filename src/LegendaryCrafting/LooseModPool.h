#pragma once
#include <cstdint>

namespace F4SE { class SerializationInterface; }

namespace b21tfa::legendarycrafting::LooseModPool {
    // "TFAO" -- effect/pool item pairs, in the shared Tales co-save stream dispatched from
    // LegendaryPerks.cpp.
    inline constexpr std::uint32_t kSaveTag = 0x4F414654;

    // A legendary effect can only be removed at a workbench, or re-attached from the inventory,
    // through a loose mod item: the engine hands the item back and lists it as a free install.
    // Fallout 4, DLC and third-party legendary effects name none, and FO76 shares one shard
    // between several effects while a MISC can be the default mod of one OMOD only. Tales ships a
    // pool of blank "Legendary Mod" items (FLST 030010) and gives each such effect one of them,
    // renamed after the effect. The engine keeps none of this in the save, so the pairs go to the
    // co-save and are applied again on every load.

    // Assigns pool items (a loaded save's pairs first) and hands LooseModReturn the item set. The first call
    // snapshots the loose mods the plugins name. Main thread, from B21_Legendary's poolsRebuilt.
    void Apply();

    void Save(const F4SE::SerializationInterface* serial);
    bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version,
                    std::uint32_t length);
    void Revert();
}
