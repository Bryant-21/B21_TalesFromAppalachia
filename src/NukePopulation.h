#pragma once

#include "NukeZoneState.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <numbers>
#include <limits>
#include <utility>
#include <vector>

namespace b21tfa::nukes {
using SpawnPoint = std::array<float, 3>;
// One roomiest (clearance, position) entry per 1024-unit square.
using SpawnGrid = std::map<std::pair<int, int>, std::pair<float, SpawnPoint>>;

enum class TriangleVerdict { Walkable, SpecialSurface, NonFinite, Steep, Cramped };

inline TriangleVerdict AddNavmeshTriangle(SpawnGrid& grid, const SpawnPoint& a, const SpawnPoint& b, const SpawnPoint& c, std::uint32_t flags)
{
    // The low 16 bits hold the plugin's triangle flags; the high half is cover data.
    // Edge links (0x7), Preferred (0x40) and Found (0x800) mark ordinary ground; any other bit is a special surface.
    if ((flags & 0xFFFF & ~0x847U) != 0) return TriangleVerdict::SpecialSurface;
    const auto finite = [](const SpawnPoint& vertex) {
        return std::ranges::all_of(vertex, [](float value) { return std::isfinite(value); });
    };
    if (!finite(a) || !finite(b) || !finite(c)) return TriangleVerdict::NonFinite;
    const std::array u{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    const std::array v{c[0] - a[0], c[1] - a[1], c[2] - a[2]};
    const std::array normal{u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
    if (std::abs(normal[2]) <= std::hypot(normal[0], normal[1])) return TriangleVerdict::Steep;
    const auto distance = [](const SpawnPoint& p, const SpawnPoint& q) { return std::hypot(p[0] - q[0], p[1] - q[1], p[2] - q[2]); };
    const std::array lengths{distance(a, b), distance(b, c), distance(c, a)};
    const float perimeter = lengths[0] + lengths[1] + lengths[2];
    // Twice the area over the perimeter is the inradius; the incenter is the point farthest from every edge.
    const float clearance = perimeter > 0 ? std::hypot(normal[0], normal[1], normal[2]) / perimeter : 0;
    if (clearance < 32) return TriangleVerdict::Cramped;
    SpawnPoint point{};
    for (std::size_t i = 0; i < point.size(); ++i)
        point[i] = (lengths[1] * a[i] + lengths[2] * b[i] + lengths[0] * c[i]) / perimeter;
    const std::pair key{static_cast<int>(std::floor(point[0] / 1024)), static_cast<int>(std::floor(point[1] / 1024))};
    const auto [entry, inserted] = grid.try_emplace(key, clearance, point);
    if (!inserted && clearance > entry->second.first) entry->second = {clearance, point};
    return TriangleVerdict::Walkable;
}

inline const SpawnPoint* SelectSpawnPoint(std::span<const SpawnPoint> points, const Zone& zone, int slot)
{
    if (slot < 0 || slot >= 72 || !std::isfinite(zone.radius) || zone.radius <= 0) return nullptr;
    std::vector<const SpawnPoint*> candidates;
    for (const auto& point : points) {
        if (Covered(std::span(&zone, 1), zone.world, point[0], point[1])) candidates.push_back(&point);
    }
    const SpawnPoint* result{};
    for (int index = 0; index <= slot; ++index) {
        const float angle = (index % 12 + 0.5F) * std::numbers::pi_v<float> / 6.0F;
        const float ring = std::sqrt((index / 12 + 0.5F) / 6.0F);
        const float x = zone.x + std::cos(angle) * zone.radius * ring;
        const float y = zone.y + std::sin(angle) * zone.radius * ring;
        result = nullptr;
        float best = std::numeric_limits<float>::max();
        for (const auto* point : candidates) {
            const float dx = (*point)[0] - x, dy = (*point)[1] - y;
            const float distance = dx * dx + dy * dy;
            if (distance < best) { result = point; best = distance; }
        }
        if (!result) return nullptr;
        std::erase_if(candidates, [result](const auto* point) {
            const float dx = (*point)[0] - (*result)[0], dy = (*point)[1] - (*result)[1];
            return dx * dx + dy * dy < 512.0F * 512.0F;
        });
    }
    return result;
}
}
