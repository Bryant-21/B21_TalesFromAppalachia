#pragma once

#include <algorithm>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <utility>

namespace b21tfa::leveled::ess {

// One axis roll, proportional over the positive weights. `unit` is in [0, 1]; the top
// edge stays on the last positive entry.
inline std::optional<std::size_t> WeightedPick(std::span<const std::pair<std::string, float>> weights, float unit)
{
    double total{};
    for (const auto& [_, weight] : weights)
        if (weight > 0) total += weight;
    if (!(total > 0)) return std::nullopt;
    const double roll = std::clamp(static_cast<double>(unit), 0.0, 1.0) * total;
    double cumulative{};
    std::optional<std::size_t> last;
    for (std::size_t i = 0; i < weights.size(); ++i) {
        if (!(weights[i].second > 0)) continue;
        cumulative += weights[i].second;
        last = i;
        if (roll < cumulative) return i;
    }
    return last;
}

// Game hours since a roll, as real seconds at the current timescale. Waiting and sleeping
// count. A non-positive timescale or a roll in the future counts as no time.
inline double ElapsedRealSeconds(double rolledAtHours, double nowHours, double timescale)
{
    if (!(timescale > 0) || !(nowHours > rolledAtHours)) return 0;
    return (nowHours - rolledAtHours) * 3600.0 / timescale;
}

struct RerollState {
    bool ignored{};
    bool loaded{};
    bool allowLoadedReroll{};
    std::optional<double> rolledAtHours;
};

inline bool RerollDue(const RerollState& state, double nowHours, double timescale, double rerollSeconds)
{
    if (state.ignored) return false;
    if (!state.rolledAtHours) return true;
    // A co-save roll newer than the game clock (an older save loaded) would never age.
    if (nowHours < *state.rolledAtHours) return true;
    if (state.loaded && !state.allowLoadedReroll) return false;
    return ElapsedRealSeconds(*state.rolledAtHours, nowHours, timescale) >= rerollSeconds;
}

}
