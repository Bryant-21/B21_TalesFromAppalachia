#pragma once

#include "PerkCardGateRules.h"
#include "PerkCardState.h"

namespace b21tfa::perkcards {

// fusionframework::perksystem id of the FO76 perk cards.
inline constexpr const char* kPerkSystem = "fo76";

// Cards run while the fo76 system is configured to own the chart and is the character's system (null: FO4's own).
inline bool CardsRun(bool ownMode, const char* activeSystem)
{
    return ownMode && activeSystem && std::string_view(activeSystem) == kPerkSystem;
}

// Pain Train's card runs on FO4's own chart chain (04D89B -> 065E3C -> 065E3D).
inline constexpr std::array<std::string_view, 3> kPainTrainRanks{"04D89B:Fallout4.esm", "065E3C:Fallout4.esm", "065E3D:Fallout4.esm"};

// FO4 chart perks and perk points belong to fusionframework::perksystem: `grants` are the chart perks the cards
// need really added (gate entry points, Pain Train), handed to perksystem::SetGrants, never added here.
struct PlayerPlan {
    std::map<std::string, std::optional<std::uint8_t>> perks;
    std::set<std::string> grants;
    std::array<float, 7> special{};
};

inline std::optional<PlayerPlan> PlanPlayerState(const State& previous, State& next, const Catalog& catalog,
    const std::map<std::string, std::uint8_t>& equipment = {})
{
    if (!next.initialized || !next.Valid(catalog)) return std::nullopt;
    PlayerPlan plan;
    for (const auto& [key, rank] : previous.appliedPerks) plan.perks[key] = std::nullopt;
    for (const auto& [key, rank] : next.effectBaseline) plan.perks[key] = rank;
    next.appliedPerks.clear();
    if (next.active) {
        if (!next.CanEquip(catalog, next.equipped, next.allocation, next.highestLevel)) return std::nullopt;
        for (const auto& [key, level] : EffectiveCards(next, catalog, equipment)) {
            const auto& rank = catalog.cards.at(key).ranks.at(level - 1);
            if (!rank.available || !next.RaceEligible(catalog.cards.at(key))) return std::nullopt;
            if (rank.nativeAdapter) continue;
            if (rank.perk.empty()) return std::nullopt;
            const auto baseline = next.effectBaseline.find(rank.perk);
            // AddPerk(0) increments to rank 1; readback and rollback use the actual stored rank.
            plan.perks[rank.perk] = baseline == next.effectBaseline.end() ? 1 : baseline->second;
            next.appliedPerks[rank.perk] = *plan.perks[rank.perk];
            if (key == "3896F9:SeventySix.esm" || key == "3A4A59:SeventySix.esm" || key == "4E84E8:SeventySix.esm") {
                for (unsigned i = 0; i + 1 < level; ++i) {
                    const auto& marker = catalog.cards.at(key).ranks[i].perk;
                    const auto existing = next.effectBaseline.find(marker);
                    plan.perks[marker] = existing == next.effectBaseline.end() ? 1 : existing->second;
                    next.appliedPerks[marker] = *plan.perks[marker];
                }
            }
            if (key == "391F26:SeventySix.esm")
                for (unsigned i = 0; i < std::min<unsigned>(level, 3); ++i) plan.grants.emplace(kPainTrainRanks[i]);
        }
        for (auto rank : SatisfiedGateRanks(EffectiveCards(next, catalog, equipment), catalog, true)) plan.grants.emplace(rank);
        for (std::size_t stat = 0; stat < 7; ++stat)
            plan.special[stat] = float(next.allocation[stat]) + next.bonuses[stat];
    } else plan.special = next.vanilla.baseSpecial;
    return plan;
}
}
