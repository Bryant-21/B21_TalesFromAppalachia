#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <nlohmann/json.hpp>

namespace b21tfa::companionprogression {
inline constexpr unsigned kMaxLevel = 50;
inline constexpr float kXpRadius = 4096;
enum Stat : unsigned { Health, Damage, Resistance, EnergyResistance, Carry, StatCount };
using Modifiers = std::array<float, StatCount>;

constexpr double Threshold(unsigned level)
{
    const auto steps = std::clamp(level, 1U, kMaxLevel) - 1;
    return 100.0 * steps * (steps + 1);
}

inline unsigned Level(double xp)
{
    unsigned level = 1;
    while (level < kMaxLevel && xp >= Threshold(level + 1)) ++level;
    return level;
}

struct Progress {
    double xp{};
    Modifiers applied{};
    bool operator==(const Progress&) const = default;
};
using Book = std::map<std::uint32_t, Progress>;

inline double ScaledXP(double amount, int percent)
{
    return std::isfinite(amount) && amount > 0 ? amount * (std::clamp(percent, 0, 100) / 100.0) : 0;
}

inline bool Award(Progress& progress, double amount, bool enabled)
{
    if (!enabled || !std::isfinite(amount) || amount <= 0) return false;
    const auto before = progress.xp;
    progress.xp += std::min(amount, Threshold(kMaxLevel) - progress.xp);
    return progress.xp != before;
}

struct Eligibility {
    bool enabled{}, member{}, loaded{}, dead{}, disabled{}, waiting{}, sameSpace{};
    float distanceSquared{};
};

inline bool CanEarn(const Eligibility& facts)
{
    return facts.enabled && facts.member && facts.loaded && !facts.dead && !facts.disabled && !facts.waiting &&
        facts.sameSpace && facts.distanceSquared >= 0 && facts.distanceSquared <= kXpRadius * kXpRadius;
}

struct Milestone {
    unsigned level;
    std::string_view key;
    Modifiers bonuses;
};
inline constexpr std::array kMilestones{
    Milestone{10, "$B21_TFA_CompanionVeteran", {0, 0, 25, 25, 0}},
    Milestone{20, "$B21_TFA_CompanionPackMule", {0, 0, 0, 0, 50}},
    Milestone{30, "$B21_TFA_CompanionCombatTraining", {0, 10, 0, 0, 0}},
    Milestone{40, "$B21_TFA_CompanionEndurance", {100, 0, 0, 0, 0}},
};

inline Modifiers Bonuses(unsigned level)
{
    level = std::clamp(level, 1U, kMaxLevel);
    Modifiers result{5.0F * (level - 1), static_cast<float>(level - 1), 0, 0, 0};
    for (const auto& perk : kMilestones)
        if (level >= perk.level)
            for (unsigned i = 0; i < StatCount; ++i) result[i] += perk.bonuses[i];
    return result;
}

inline Modifiers Difference(const Modifiers& desired, const Modifiers& applied)
{
    Modifiers result;
    for (unsigned i = 0; i < StatCount; ++i) result[i] = desired[i] - applied[i];
    return result;
}

inline float HealthDamageDelta(float current, float maximum, float bonusDelta)
{
    if (!std::isfinite(current) || !std::isfinite(maximum) || current <= 0 || maximum <= 0 || maximum + bonusDelta <= 0)
        return 0;
    return -bonusDelta * (1 - std::clamp(current / maximum, 0.0F, 1.0F));
}

template<class Card>
std::uint8_t SharedRank(unsigned level, bool enabled, const Card& card)
{
    const auto desired = enabled ? 1U + unsigned(level >= 20) + unsigned(level >= 40) : 1U;
    for (auto rank = std::min<std::size_t>(desired, card.ranks.size()); rank; --rank)
        if (card.ranks[rank - 1].available) return static_cast<std::uint8_t>(rank);
    return 0;
}

inline std::string Encode(const Book& book)
{
    auto rows = nlohmann::json::array();
    for (const auto& [actor, progress] : book)
        rows.push_back({{"actor", actor}, {"xp", progress.xp}, {"applied", progress.applied}});
    return rows.dump();
}

template<class Resolve>
std::optional<Book> Decode(std::string_view bytes, Resolve resolve)
{
    try {
        const auto rows = nlohmann::json::parse(bytes);
        if (!rows.is_array() || rows.size() > 16384) return std::nullopt;
        Book decoded;
        for (const auto& row : rows) {
            const auto actor = row.at("actor").get<std::uint32_t>();
            const Progress progress{row.at("xp").get<double>(), row.at("applied").get<Modifiers>()};
            if (!actor || row.at("actor") != actor || !std::isfinite(progress.xp) || progress.xp < 0 ||
                progress.xp > Threshold(kMaxLevel)) return std::nullopt;
            const auto maximum = Bonuses(kMaxLevel);
            for (unsigned i = 0; i < StatCount; ++i)
                if (!std::isfinite(progress.applied[i]) || progress.applied[i] < 0 || progress.applied[i] > maximum[i])
                    return std::nullopt;
            if (const auto id = resolve(actor); id && !decoded.emplace(id, progress).second) return std::nullopt;
        }
        return decoded;
    } catch (const nlohmann::json::exception&) {
        return std::nullopt;
    }
}
}
