#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>

namespace b21tfa::roaming {

// One ambient encounter roll every 600 s with a one-in-three chance, uniformly over the enabled
// kinds. At most one runs at a time.
enum class Kind : int { None = 0, Horde = 1, Swarm = 2, Boss = 3 };

// Papyrus reads this as an Int: 0 nothing, 1-3 start that Kind, -1 stop the active encounter.
inline constexpr int kAbandon = -1;

struct Settings {
    bool enabled = true;
    float pulseSeconds = 600.0F;
    int chance = 33;
    int minLevel = 5;
    bool hordes = true;
    bool swarms = true;
    bool bosses = true;
    float spawnDistance = 3000.0F;
    float abandonDistance = 12000.0F;
    int swarmWavesMin = 2;
    int swarmWavesMax = 4;
};

// An encounter the player left this long beyond the abandon distance is stopped, which deletes
// its spawns; one that has run this long is stopped the moment the player is beyond it at all.
inline constexpr float kAbandonAfterFarSeconds = 300.0F;
inline constexpr float kMaxAgeSeconds = 3600.0F;

struct State {
    float sincePulse = 0.0F;
    std::uint32_t active = 0;  // quest form id; 0 when none is tracked
    Kind kind = Kind::None;
    float age = 0.0F;
    float farSeconds = 0.0F;
};

struct World {
    bool inAppalachia = false;
    bool interior = false;
    bool inCombat = false;
    bool engaged = false;  // the player has joined a public event or activity
    int level = 1;
    std::uint32_t running = 0;  // a roaming quest that is running, tracked or not
    Kind runningKind = Kind::None;
    std::optional<float> anchorDistance;  // player to the running encounter's anchor
};

// percent: 0-99 chance roll. pick: any non-negative number, reduced over the enabled kinds.
struct Rolls {
    int percent = 0;
    int pick = 0;
};

struct Step {
    State state;
    int action = 0;
};

inline Settings Sanitize(Settings settings)
{
    const auto finiteOr = [](float value, float fallback) { return std::isfinite(value) ? value : fallback; };
    settings.pulseSeconds = std::clamp(finiteOr(settings.pulseSeconds, 600.0F), 60.0F, 7200.0F);
    settings.chance = std::clamp(settings.chance, 0, 100);
    settings.minLevel = std::clamp(settings.minLevel, 1, 500);
    settings.spawnDistance = std::clamp(finiteOr(settings.spawnDistance, 3000.0F), 1000.0F, 6000.0F);
    settings.abandonDistance = std::clamp(finiteOr(settings.abandonDistance, 12000.0F), 6000.0F, 40000.0F);
    settings.swarmWavesMin = std::clamp(settings.swarmWavesMin, 1, 5);
    settings.swarmWavesMax = std::clamp(settings.swarmWavesMax, settings.swarmWavesMin, 5);
    return settings;
}

inline Step Advance(State state, float seconds, const World& world, Rolls rolls, Settings settings)
{
    settings = Sanitize(settings);
    seconds = std::isfinite(seconds) ? std::max(0.0F, seconds) : 0.0F;

    if (world.running != state.active) {
        // A finished encounter is forgotten; one started elsewhere (console, the quest's own fallback) is adopted.
        state.active = world.running;
        state.kind = world.running ? world.runningKind : Kind::None;
        state.age = 0.0F;
        state.farSeconds = 0.0F;
    }
    if (state.active) {
        state.age += seconds;
        const bool beyond = world.anchorDistance && *world.anchorDistance > settings.abandonDistance;
        state.farSeconds = beyond ? state.farSeconds + seconds : 0.0F;
        if (state.farSeconds >= kAbandonAfterFarSeconds || (state.age >= kMaxAgeSeconds && beyond))
            return {state, kAbandon};
    }

    if (!settings.enabled) {
        state.sincePulse = 0.0F;
        return {state, 0};
    }
    if (!world.inAppalachia) return {state, 0};
    state.sincePulse = std::min(state.sincePulse + seconds, settings.pulseSeconds);
    if (state.sincePulse < settings.pulseSeconds) return {state, 0};
    // A due roll waits, retried every pulse, until the player is outdoors and out of a fight.
    if (world.interior || world.inCombat || world.engaged) return {state, 0};

    state.sincePulse = 0.0F;
    if (state.active || world.level < settings.minLevel) return {state, 0};
    if (rolls.percent >= settings.chance) return {state, 0};

    std::array<Kind, 3> enabled{};
    std::size_t count = 0;
    if (settings.hordes) enabled[count++] = Kind::Horde;
    if (settings.swarms) enabled[count++] = Kind::Swarm;
    if (settings.bosses) enabled[count++] = Kind::Boss;
    if (count == 0) return {state, 0};
    const auto pick = static_cast<std::size_t>(std::max(0, rolls.pick)) % count;
    return {state, static_cast<int>(enabled[pick])};
}

// Bosses and alphas scale with the level band they spawn for; Tales ranks run 1-5.
inline int BossRank(int level)
{
    if (level >= 50) return 3;
    if (level >= 20) return 2;
    return 1;
}

inline int SwarmWaves(const Settings& settings, int roll)
{
    const auto sane = Sanitize(settings);
    const int span = sane.swarmWavesMax - sane.swarmWavesMin + 1;
    return sane.swarmWavesMin + std::max(0, roll) % span;
}

}
