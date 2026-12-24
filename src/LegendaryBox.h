#pragma once

#include <algorithm>
#include <cstdint>

namespace RE { class TESBoundObject; class TESObjectMISC; }
namespace b21tfa::legendarybox {
enum class Kind { Armor, Melee, Ranged, PowerArmor, Mystery };
constexpr int ArtworkTier(int tier) { return std::clamp(tier, 1, 3); }
constexpr std::uint32_t MaterialSwap(Kind kind, int tier)
{
    constexpr std::uint32_t swaps[5][3]{
        {0, 0x544689, 0x54468A},
        {0x544683, 0x544684, 0x544685},
        {0x544686, 0x544687, 0x544688},
        {0x60CB3E, 0x60CB3F, 0x60CB40},
        {0x5619DB, 0x5619DC, 0x5619DD}};
    return swaps[static_cast<unsigned>(kind)][ArtworkTier(tier) - 1];
}
bool Apply(RE::TESObjectMISC& item, int tier, Kind kind = Kind::Mystery);
int Tier(const RE::TESBoundObject* item);
RE::TESObjectMISC* Preview(Kind kind, int tier);
}
