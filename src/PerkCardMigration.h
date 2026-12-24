#pragma once

#include "PerkCardRuntime.h"
#include "PerkCardState.h"
#include <cmath>

namespace b21tfa::perkcards {

struct MigrationAllocation {
    Special allocation{};
    Special permanent{};
    std::uint32_t bonusCredits{};

    bool AssignBonus(std::uint8_t stat)
    {
        if (!bonusCredits || stat >= 7 || permanent[stat] == UINT8_MAX) return false;
        ++permanent[stat];
        --bonusCredits;
        return true;
    }
};

inline std::optional<MigrationAllocation> PlanMigrationAllocation(const std::array<float, 7>& base,
    const Special& training, const Special& knownPermanent)
{
    MigrationAllocation result;
    result.permanent = knownPermanent;
    std::array<std::uint32_t, 7> remaining{};
    for (std::size_t index = 0; index < base.size(); ++index) {
        const auto value = base[index] - training[index] - knownPermanent[index];
        if (!std::isfinite(value) || std::floor(value) != value || value < 1 || value > 255) return std::nullopt;
        remaining[index] = static_cast<std::uint32_t>(value);
    }
    const auto total = std::accumulate(remaining.begin(), remaining.end(), 0U);
    if (total < 28) return std::nullopt;
    result.bonusCredits = total - 28;
    // Old saves lose the book's selected stat. Preserve its value as freely assigned permanent credit.
    for (auto excess = result.bonusCredits; excess; --excess)
        --*std::max_element(remaining.begin(), remaining.end());
    for (std::size_t index = 0; index < remaining.size(); ++index) {
        if (remaining[index] > 10) return std::nullopt;
        result.allocation[index] = static_cast<std::uint8_t>(remaining[index]);
    }
    return result;
}

// Saves from before fusionframework::perksystem: active cards had stripped the FO4 chart perks and points into
// `vanilla` and really added the chart perks now granted through the framework (gate ranks, Pain Train). Give the
// player back the first, take the second off, and drop both from the state, before the framework sets aside afresh.
struct LegacyRelease {
    std::map<std::string, std::uint8_t> restore;
    std::vector<std::string> remove;
    std::int32_t points{};
};

inline bool IsFrameworkGrant(std::string_view key)
{
    if (std::ranges::find(kPainTrainRanks, key) != kPainTrainRanks.end()) return true;
    for (const auto& gate : kVanillaGates)
        if (gate.grant && std::ranges::find(gate.ranks, key) != gate.ranks.end()) return true;
    return false;
}

inline std::optional<LegacyRelease> ReleaseLegacyVanilla(State& state)
{
    LegacyRelease result;
    for (auto it = state.appliedPerks.begin(); it != state.appliedPerks.end();) {
        if (!IsFrameworkGrant(it->first)) { ++it; continue; }
        // A rank the player had before the cards stays theirs; the restore below finds it present.
        if (!state.vanilla.perks.contains(it->first)) result.remove.push_back(it->first);
        it = state.appliedPerks.erase(it);
    }
    // Inactive cards had already given the snapshot back to the player.
    if (state.active) {
        result.restore = state.vanilla.perks;
        result.points = state.vanilla.perkPoints;
    }
    const bool legacy = !result.remove.empty() || !state.vanilla.perks.empty() || state.vanilla.perkPoints;
    if (!legacy) return std::nullopt;
    state.vanilla.perks.clear();
    state.vanilla.perkPoints = 0;
    ++state.revision;
    return result;
}

inline bool InitializeMigration(State& state, const Catalog& catalog, const VanillaSnapshot& snapshot,
    const MigrationAllocation& allocation, std::uint32_t level)
{
    if (State::Total(allocation.allocation) != 28) return false;
    auto next = state;
    if (!next.Initialize(catalog, snapshot, allocation.allocation, level)) return false;
    next.bonuses = allocation.permanent;
    next.bonusPoints = allocation.bonusCredits;
    state = std::move(next);
    return true;
}
}
