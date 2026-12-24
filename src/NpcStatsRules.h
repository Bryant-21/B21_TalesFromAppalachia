#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "NpcStatsCatalog.h"

// FO76's level-scaled enemy stats from the catalog.
namespace b21tfa::npcstats {

inline std::optional<float> CurveValue(const Catalog& catalog, std::string_view key, float level)
{
    if (key.empty()) return std::nullopt;
    const auto found = catalog.curves.find(std::string(key));
    return found == catalog.curves.end() ? std::nullopt : CurveAt(found->second, level);
}

// A PRPS row: the curve's value replaces the flat one; the flat value stands when the curve
// doesn't resolve.
inline float PropertyAt(const Catalog& catalog, const Property& row, float level)
{
    return CurveValue(catalog, row.curve, level).value_or(row.value);
}

inline float PropertyAt(const Catalog& catalog, const Properties& rows, std::string_view av, float level)
{
    const auto found = rows.find(std::string(av));
    return found == rows.end() ? 0.0f : PropertyAt(catalog, found->second, level);
}

// The FO76 race behind a runtime race. Several FO76 races can map onto one output race; the
// NPC's own FO76 race decides between them, and nothing is guessed beyond that.
inline const Race* RaceFor(const Catalog& catalog, const Npc& npc, std::string_view runtimeRace)
{
    const auto found = catalog.racesByOutput.find(std::string(runtimeRace));
    if (found == catalog.racesByOutput.end()) return nullptr;
    const auto& candidates = found->second;
    if (candidates.size() == 1) return &catalog.races.at(candidates.front());
    if (std::ranges::find(candidates, npc.race) == candidates.end()) return nullptr;
    return &catalog.races.at(npc.race);
}

// What FO4 itself already holds for a base: its class value, its race's baked value (used when
// no FO76 race is known) and, for auto-calc health, its class share.
struct Baked {
    int classShare{};
    float raceBaked{};
    float classValue{};
};

// FO4 splits (level - 1) * iAVDhmsLevelUp between Health and AP by class weight;
// it is stored with a level bonus in an int16 (TESNPC::AutoCalcSkillsAttributes):
//   int16(int((L - 1) * fNPCHealthLevelBonus) + int16(int(race)) + int(npc)) + share.
// A field computed at another level yields an impossible share, which counts as none.
inline int ClassShare(std::int16_t stored, int level, float levelBonus, float raceBaked, float npcBaked,
                      int pointsPerLevel)
{
    const int known = static_cast<int>(static_cast<float>(level - 1) * levelBonus) +
                      static_cast<std::int16_t>(static_cast<int>(raceBaked)) + static_cast<int>(npcBaked);
    const int share = static_cast<std::int16_t>(stored - known);
    return share >= 0 && share <= std::max(level - 1, 0) * pointsPerLevel ? share : 0;
}

inline float RaceTerm(const Catalog& catalog, const Race* race, std::string_view av, float level, float baked)
{
    return race ? PropertyAt(catalog, race->properties, av, level) : baked;
}

// Auto-calc: int(CVT0(L)) + int(race(L)) + int(npc(L)) + class share, with no
// fNPCHealthLevelBonus. Otherwise the property sheets at the level, as for any other value.
inline float Health(const Catalog& catalog, const Npc& npc, const Race* race, float level, const Baked& baked,
                    std::string_view healthAv = "Fallout4.esm:0002D4")
{
    const float raceTerm = RaceTerm(catalog, race, healthAv, level, baked.raceBaked);
    const float npcTerm = PropertyAt(catalog, npc.properties, healthAv, level);
    if (!npc.autoCalc) return raceTerm + npcTerm + baked.classValue;
    const int curve = static_cast<int>(CurveValue(catalog, npc.healthCurve, level).value_or(0.0f));
    return static_cast<float>(baked.classShare + curve + static_cast<int>(raceTerm) + static_cast<int>(npcTerm));
}

// race(L) + npc(L), plus FO4's class value.
inline float Resist(const Catalog& catalog, const Npc& npc, const Race* race, std::string_view av, float level,
                    const Baked& baked)
{
    return RaceTerm(catalog, race, av, level, baked.raceBaked) + PropertyAt(catalog, npc.properties, av, level) +
           baked.classValue;
}

// FO4 sums the baked race and NPC values into a typed resistance itself; this is what the FO76
// values add on top. The class value is the same on both sides.
inline float ResistDelta(const Catalog& catalog, const Npc& npc, const Race* race, std::string_view av, float level,
                         float raceBaked, float npcBaked)
{
    return Resist(catalog, npc, race, av, level, {.raceBaked = raceBaked}) - raceBaked - npcBaked;
}

// race XP + int(CVT2(L)) + the NPC's XP offset, for auto-calc NPCs only.
inline std::optional<int> Xp(const Catalog& catalog, const Npc& npc, const Race* race, float level, int offset)
{
    if (!npc.autoCalc) return std::nullopt;
    const auto curve = CurveValue(catalog, npc.xpCurve, level);
    if (!curve) return std::nullopt;
    const int xp = (race ? race->xp : 0) + static_cast<int>(*curve) + offset;
    return std::clamp(xp, -32768, 32767);
}

// The FO76 value over the number baked into the converted record. An NPC's weapon and explosion
// curves are read at the NPC's level.
inline float Factor(const Catalog& catalog, const Scaled& row, float level)
{
    const auto value = CurveValue(catalog, row.curve, level);
    return value && row.baked > 0.0f ? *value / row.baked : 1.0f;
}

// Unarmed attacks use an FO4 weapon record; its own damage is the baseline.
inline float UnarmedFactor(const Catalog& catalog, std::string_view curve, float runtimeBase, float level)
{
    const auto value = CurveValue(catalog, curve, level);
    return value && runtimeBase > 0.0f ? *value / runtimeBase : 1.0f;
}

// Armor resistances are the curve at the item's level, truncated.
// A worn NPC item's level is the wearer's.
inline float ArmorDelta(const Catalog& catalog, const Scaled& row, float level)
{
    const auto value = CurveValue(catalog, row.curve, level);
    return value ? static_cast<float>(static_cast<int>(*value)) - row.baked : 0.0f;
}

// A damage-type value as the engine stores it (u32): an OMOD that takes it below zero wraps it, so
// anything above INT32_MAX is a negative and must never be scaled.
inline std::optional<std::uint32_t> ScalableTypeValue(std::uint32_t stored)
{
    return stored > 0 && stored <= 0x7FFFFFFFu ? std::optional{stored} : std::nullopt;
}

// A curve's change never takes a piece's own value below zero (negative DR adds damage).
inline float ClampedDelta(float delta, float current) { return std::max(delta, -std::max(current, 0.0F)); }

}  // namespace b21tfa::npcstats
