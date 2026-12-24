#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cmath>
#include <span>
#include <string>
#include <vector>

namespace b21tfa::pets {
enum class Species : unsigned { Dog, Cat, Radhog, Deathclaw };
enum class Command : unsigned { Follow, Stay, Protect, Attack };

struct Home {
    std::uint32_t furniture{}, reference{}, actor{};
    Species species{};
    std::string name;
    std::vector<std::uint32_t> apparel;
    bool stored{};
};

struct Progression {
    double xp{};
    std::vector<std::uint64_t> claimed;
    double fetchTime{}, nukeTime{};
};

inline bool CanClaim(const Progression& progress, std::uint64_t uid, unsigned requiredLevel,
    unsigned level, std::span<const std::uint64_t> prerequisites, bool available)
{
    return available && uid && requiredLevel && level >= requiredLevel &&
        std::ranges::find(progress.claimed, uid) == progress.claimed.end() &&
        std::ranges::all_of(prerequisites, [&](auto required) {
            return std::ranges::find(progress.claimed, required) != progress.claimed.end();
        });
}

template<class Deliver>
bool Claim(Progression& progress, std::uint64_t uid, unsigned requiredLevel, unsigned level,
    std::span<const std::uint64_t> prerequisites, bool available, Deliver deliver)
{
    if (!CanClaim(progress, uid, requiredLevel, level, prerequisites, available)) return false;
    progress.claimed.push_back(uid);
    try { if (deliver()) return true; }
    catch (...) { std::erase(progress.claimed, uid); throw; }
    std::erase(progress.claimed, uid);
    return false;
}

inline float PassiveBonus(float base, float multiplier)
{
    return std::max(0.0F, base) * (multiplier - 1.0F);
}

template<class Deliver>
void AdvanceGift(double& elapsed, double delta, double interval, bool active, Deliver deliver)
{
    if (!active || !std::isfinite(delta) || delta <= 0 || !std::isfinite(interval) || interval <= 0) return;
    elapsed = std::min(interval, elapsed + delta);
    if (elapsed >= interval && deliver()) elapsed = 0;
}

inline unsigned Level(double xp, std::span<const double> thresholds)
{
    return std::max(1U, static_cast<unsigned>(std::upper_bound(thresholds.begin(), thresholds.end(), xp) - thresholds.begin()));
}

inline void AwardXp(Progression& progress, std::span<const double> thresholds, double amount, bool available)
{
    if (!available || thresholds.empty() || !std::isfinite(amount) || amount <= 0 || progress.xp >= thresholds.back()) return;
    progress.xp = std::min(thresholds.back(), progress.xp + amount);
}

struct State {
    std::vector<Home> homes;
    std::array<Progression, 4> progress;
    std::uint32_t worldHome{};
    Command command{Command::Follow};

    Home* Find(std::uint32_t reference)
    {
        const auto found = std::ranges::find(homes, reference, &Home::reference);
        return found == homes.end() ? nullptr : &*found;
    }

    bool CanPlace(std::uint32_t furniture, std::uint32_t movingReference = 0) const
    {
        return std::ranges::none_of(homes, [&](const Home& home) {
            return !home.stored && home.furniture == furniture && home.reference != movingReference;
        });
    }

    bool AddHome(Home home)
    {
        if (!home.furniture || !home.reference || !home.actor || static_cast<unsigned>(home.species) >= progress.size() ||
            std::ranges::any_of(homes, [&](const Home& other) { return other.furniture == home.furniture; }) || Find(home.reference) ||
            std::ranges::any_of(homes, [&](const Home& other) { return other.actor == home.actor; })) return false;
        homes.push_back(std::move(home));
        return true;
    }

    bool Assign(std::uint32_t reference)
    {
        const auto* home = Find(reference);
        if (reference && (!home || home->stored)) return false;
        worldHome = reference;
        command = Command::Follow;
        return true;
    }

    void Store(std::uint32_t reference)
    {
        if (auto* home = Find(reference)) home->stored = true;
        if (worldHome == reference) Assign(0);
    }

    bool ReplaceStored(std::uint32_t furniture, std::uint32_t reference)
    {
        if (!reference || Find(reference)) return false;
        const auto found = std::ranges::find(homes, furniture, &Home::furniture);
        if (found == homes.end() || !found->stored) return false;
        found->reference = reference;
        found->stored = false;
        return true;
    }

    void Remove(std::uint32_t reference)
    {
        std::erase_if(homes, [&](const Home& home) { return home.reference == reference; });
        if (worldHome == reference) Assign(0);
    }

    const Progression& Progress(std::uint32_t reference) const
    {
        const auto found = std::ranges::find(homes, reference, &Home::reference);
        static const Progression empty;
        return found == homes.end() ? empty : progress[static_cast<unsigned>(found->species)];
    }
};
}
