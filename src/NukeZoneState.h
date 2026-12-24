#pragma once

#include <cmath>
#include <cstdint>
#include <span>

namespace b21tfa::nukes {
// What a journal row re-rolled: kRepickNone rows are swap-era replacements or flora Tales enabled.
inline constexpr int kRepickNone = 0, kRepickActor = 1, kRepickItem = 2;

struct Zone {
    std::uint32_t world{};
    float x{}, y{}, radius{};
    std::uint32_t region{};  // the silo's EN07 BlastRegion: NukeRegionA/B/C
};

inline float AdvanceClock(double& accumulated, float seconds, bool playing)
{
    if (!playing || !std::isfinite(seconds) || seconds <= 0) return 0;
    accumulated += seconds;
    if (accumulated < 1.0) return 0;
    const auto elapsed = static_cast<float>(accumulated);
    accumulated = 0;
    return elapsed;
}

inline bool Covered(std::span<const Zone> zones, std::uint32_t world, float x, float y)
{
    for (const auto& zone : zones) {
        if (zone.world != world || !std::isfinite(zone.radius) || zone.radius <= 0) continue;
        const double dx = static_cast<double>(x) - zone.x;
        const double dy = static_cast<double>(y) - zone.y;
        if (dx * dx + dy * dy <= static_cast<double>(zone.radius) * zone.radius) return true;
    }
    return false;
}

// 849 GetIsInRegion on a nuke region: inside that region's silo's blast area.
inline bool InRegionZone(std::span<const Zone> zones, std::uint32_t region, std::uint32_t world, float x, float y)
{
    for (const auto& zone : zones)
        if (region && zone.region == region && Covered(std::span(&zone, 1), world, x, y)) return true;
    return false;
}
}
