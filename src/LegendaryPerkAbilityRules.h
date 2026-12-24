#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace b21tfa::legendary::abilities {

struct Cooldown { float remaining{}, total{}; };
struct GeneratorRule { float seconds; std::uint32_t amount, maximum; };
inline constexpr std::array<GeneratorRule, 4> kBrawling{{{3600, 1, 3}, {3000, 1, 4}, {2400, 1, 5}, {2400, 2, 5}}};
inline constexpr std::array<GeneratorRule, 4> kSurvival{{{1800, 1, 5}, {1500, 1, 6}, {1200, 1, 7}, {1200, 2, 10}}};
inline constexpr std::array<float, 4> kRebootSeconds{600, 480, 360, 120};
inline constexpr std::array<float, 4> kExplosionChance{10, 13, 16, 20};
inline constexpr std::array<float, 4> kDetonationChance{20, 30, 40, 50};
inline constexpr std::array<float, 4> kPalmChance{5, 10, 15, 20};
inline constexpr std::array<float, 4> kSplashFraction{.2F, .3F, .4F, .6F};
// Source spells 79801C/79801D/79801F/79801E: health restored over one second and Feral (of 7200) removed per kill.
inline constexpr std::array<float, 4> kActionDietHealth{2, 4, 6, 8};
inline constexpr std::array<float, 4> kActionDietFeral{144, 216, 288, 360};

constexpr bool ValidRank(unsigned rank) { return rank >= 1 && rank <= 4; }
inline bool Proc(unsigned rank, const std::array<float, 4>& chances, float percent)
{
    return ValidRank(rank) && std::isfinite(percent) && percent >= 0 && percent < chances[rank - 1];
}

inline std::uint32_t Generate(float& elapsed, const GeneratorRule& rule, float delta, std::uint32_t held)
{
    if (!std::isfinite(delta) || delta <= 0) return 0;
    elapsed = std::min(rule.seconds, elapsed + delta);
    if (elapsed < rule.seconds) return 0;
    elapsed = 0;
    return held >= rule.maximum ? 0 : std::min(rule.amount, rule.maximum - held);
}

inline bool RebootEligible(unsigned rank, bool powerArmor, bool alive, float health, float remaining)
{
    return ValidRank(rank) && powerArmor && alive && std::isfinite(health) && health <= 0 && remaining <= 0;
}

struct Debuff {
    float remaining{};
    unsigned rank{};
    void Apply(unsigned next) { if (ValidRank(next)) { remaining = 10; rank = std::max(rank, next); } }
    float Multiplier() const { return remaining > 0 && ValidRank(rank) ? 1 + .1F * rank : 1; }
    void Tick(float delta) { remaining = std::max(0.0F, remaining - delta); if (remaining == 0) rank = 0; }
    bool Valid() const { return std::isfinite(remaining) && remaining >= 0 && remaining <= 10 && rank <= 4; }
};

struct Timers {
    std::array<float, 2> generators{};
    Cooldown reboot;
    float electricHealing{};
    bool Valid() const
    {
        return std::isfinite(generators[0]) && generators[0] >= 0 && generators[0] <= 3600 &&
            std::isfinite(generators[1]) && generators[1] >= 0 && generators[1] <= 1800 &&
            std::isfinite(reboot.remaining) && std::isfinite(reboot.total) && reboot.remaining >= 0 &&
            reboot.remaining <= reboot.total && reboot.total <= 600 &&
            std::isfinite(electricHealing) && electricHealing >= 0 && electricHealing <= 2;
    }
};
}
