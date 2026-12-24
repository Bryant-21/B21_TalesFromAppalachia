#pragma once

#include <cmath>
#include <optional>

namespace b21tfa::fishing {

struct WaterSettings {
    float lineDistance{300.0f};
    float downDistance{500.0f};
    float heightOffset{100.0f};
    float depthRadius{50.0f};
};

struct WaterPoint { float x{}, y{}, z{}; };
struct WaterHit { WaterPoint point; bool water{}; };
enum class WaterReject { none, unavailable, dry, shallow, obstructed };
enum class WaterLayers { all, exceptWater };
struct WaterTarget { WaterPoint point; WaterReject rejection{WaterReject::unavailable}; };

template <class Pick>
WaterTarget FindWater(WaterPoint player, float yaw, const WaterSettings& settings, Pick&& pick)
{
    WaterPoint start{player.x + std::sin(yaw) * settings.lineDistance,
                     player.y + std::cos(yaw) * settings.lineDistance,
                     player.z + settings.heightOffset};
    WaterPoint end{start.x, start.y, start.z - settings.downDistance};
    const auto surface = pick(start, end, WaterLayers::all);
    if (!surface || !surface->water) return {{}, WaterReject::dry};
    // The closest non-water hit is the nearest obstruction.
    const auto bottom = pick(start, end, WaterLayers::exceptWater);
    if (bottom) {
        const auto dx = surface->point.x - bottom->point.x;
        const auto dy = surface->point.y - bottom->point.y;
        const auto dz = surface->point.z - bottom->point.z;
        if (dx * dx + dy * dy + dz * dz <= settings.depthRadius * settings.depthRadius)
            return {{}, WaterReject::shallow};
    }
    player.z += settings.heightOffset;
    const auto obstruction = pick(player, surface->point, WaterLayers::all);
    if (obstruction && !obstruction->water) return {{}, WaterReject::obstructed};
    return {surface->point, WaterReject::none};
}

}
