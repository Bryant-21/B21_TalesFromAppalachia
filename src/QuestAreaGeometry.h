#pragma once

#include <cmath>
#include <cstdint>
#include <numbers>
#include <string_view>

namespace b21tfa::areas {
struct Point {
    double x{}, y{}, z{};
    bool operator==(const Point&) const = default;
};

inline double CompassBearing(Point from, Point to)
{
    const auto x = to.x - from.x, y = to.y - from.y;
    // FO4's unclamped angle differs from atan2 by one turn in the southwest quadrant.
    if (y != 0) return std::atan(x / y) + (y < 0 ? std::numbers::pi : 0);
    return x > 0 ? std::numbers::pi / 2 : x < 0 ? std::numbers::pi * 1.5 : 0;
}

inline Point Center(Point target, double radius, bool centered, std::string_view key)
{
    if (centered) return target;
    // A stable per-instance offset avoids revealing the target or moving the area on reload.
    std::uint64_t hash = 14695981039346656037ULL;
    for (const auto byte : key) { hash ^= static_cast<unsigned char>(byte); hash *= 1099511628211ULL; }
    const auto angle = static_cast<double>(hash & 0xffffffff) / 4294967296.0 * 2 * std::numbers::pi;
    const auto distance = radius * (0.25 + static_cast<double>(hash >> 32) / 4294967296.0 * 0.5);
    target.x += std::sin(angle) * distance;
    target.y += std::cos(angle) * distance;
    return target;
}

inline bool Inside(Point player, Point center, double radius, bool sameSpace)
{
    const auto dx = player.x - center.x, dy = player.y - center.y;
    return sameSpace && std::isfinite(radius) && radius > 0 && dx * dx + dy * dy <= radius * radius;
}
}
