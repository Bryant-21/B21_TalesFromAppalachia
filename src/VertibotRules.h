#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace b21tfa::vertibots {

// Papyrus reads Float[4]: the three clocks, then this as a whole number.
enum class Action : int { None = 0, Patrol = 1, LaunchCard = 2, AirDrop = 3 };

struct Settings {
    bool patrols = true;
    float patrolMinutes = 20.0F;
    int patrolChance = 50;
    bool launchCard = true;
    float launchCardMinutes = 10.0F;
    bool airDrops = true;
    float airDropMinutes = 45.0F;
    int airDropChance = 40;
};

// Seconds until each schedule is due.
struct Clocks {
    float patrol;
    float launchCard;
    float airDrop;
};

// A new character's first patrol, launch-card patrol and air drop, counted from entering Appalachia.
inline constexpr Clocks kFirstClocks{480.0F, 900.0F, 1200.0F};

struct Busy {
    bool patrol;
    bool launchCard;
    bool airDrop;
};

// 0-99 per chance roll.
struct Rolls {
    int patrol;
    int airDrop;
};

struct Step {
    Clocks clocks;
    Action action;
};

inline float IntervalSeconds(float minutes)
{
    return (std::isfinite(minutes) ? std::max(1.0F, minutes) : 1.0F) * 60.0F;
}

// One action at most per pulse, launch card first. A schedule that comes due while its encounter is
// still running waits a full interval from then, so a finished encounter is never replaced at once;
// one that comes due on a pulse that already acted stays due for the next pulse. A disabled schedule
// keeps its clock.
inline Step Advance(Clocks clocks, float seconds, Busy busy, Rolls rolls, const Settings& settings)
{
    const float elapsed = std::isfinite(seconds) ? std::max(0.0F, seconds) : 0.0F;
    Action action = Action::None;
    const auto tick = [&](float& clock, bool enabled, bool running, float minutes, int chance, int roll, Action candidate) {
        if (!enabled) return;
        clock -= elapsed;
        if (clock > 0.0F) return;
        if (running) {
            clock = IntervalSeconds(minutes);
            return;
        }
        if (action != Action::None) {
            clock = 0.0F;
            return;
        }
        clock = IntervalSeconds(minutes);
        if (roll < std::clamp(chance, 0, 100)) action = candidate;
    };
    tick(clocks.launchCard, settings.launchCard, busy.launchCard, settings.launchCardMinutes, 100, 0, Action::LaunchCard);
    tick(clocks.airDrop, settings.airDrops, busy.airDrop, settings.airDropMinutes, settings.airDropChance, rolls.airDrop,
        Action::AirDrop);
    tick(clocks.patrol, settings.patrols, busy.patrol, settings.patrolMinutes, settings.patrolChance, rolls.patrol,
        Action::Patrol);
    return {clocks, action};
}

// A save without state, or with an unreadable one, starts from kFirstClocks.
inline Clocks Decode(std::span<const float> encoded)
{
    // Advance always leaves the clock it acted on positive, so three zeros are Papyrus's `new Float[4]`.
    if (encoded.size() < 3 || (encoded[0] == 0.0F && encoded[1] == 0.0F && encoded[2] == 0.0F)) return kFirstClocks;
    const auto clock = [](float value, float fallback) { return std::isfinite(value) ? value : fallback; };
    return {clock(encoded[0], kFirstClocks.patrol), clock(encoded[1], kFirstClocks.launchCard),
        clock(encoded[2], kFirstClocks.airDrop)};
}

inline std::array<float, 4> Encode(const Step& step)
{
    return {step.clocks.patrol, step.clocks.launchCard, step.clocks.airDrop, static_cast<float>(step.action)};
}

struct Point {
    float x;
    float y;
    float z;
};

// The nearest candidate between minDistance and maxDistance from `from`, or with `randomRoll` in [0, 1)
// a uniformly chosen one of them.
inline std::optional<std::size_t> PickMarker(std::span<const Point> candidates, Point from, float minDistance,
    float maxDistance, std::optional<double> randomRoll = std::nullopt)
{
    const float low = std::max(0.0F, minDistance);
    const float high = std::max(low, maxDistance);
    std::vector<std::size_t> inRange;
    std::optional<std::size_t> nearest;
    float nearestDistance = 0.0F;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const float dx = candidates[i].x - from.x, dy = candidates[i].y - from.y, dz = candidates[i].z - from.z;
        const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (!std::isfinite(distance) || distance < low || distance > high) continue;
        inRange.push_back(i);
        if (!nearest || distance < nearestDistance) {
            nearest = i;
            nearestDistance = distance;
        }
    }
    if (!randomRoll || inRange.empty()) return nearest;
    const double roll = std::clamp(*randomRoll, 0.0, 1.0);
    const auto index = std::min(inRange.size() - 1, static_cast<std::size_t>(roll * static_cast<double>(inRange.size())));
    return inRange[index];
}

}
