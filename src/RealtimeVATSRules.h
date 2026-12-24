#pragma once

#include "ItemRules.h"
#include "PluginCatalog.h"
#include "PluginCatalogRules.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

#include <RE/W/WEAPON_TYPE.h>

// Formulas follow FO4's engine, with FO76's changes to them.
namespace b21tfa::realtimevats {

constexpr std::uint32_t kTorso = 0;
constexpr int kRangedAttackAction = 4;
constexpr float kTargetLostGraceSeconds = 1.0F;
constexpr float kTargetStickiness = 0.05F;

// WEAPON_TYPE is an ordinal: CommonLib's TEnumSet::any (and IsThrownWeapon) bit-test it, which
// classifies every gun (9) as a grenade/mine (10/11) and kept the session from ever starting.
constexpr bool SupportedWeaponType(RE::WEAPON_TYPE type)
{
    return type == RE::WEAPON_TYPE::kGun || type == RE::WEAPON_TYPE::kBow;
}

// FO76 aims at the body unless a limb-targeting card (Concentrated Fire) is equipped. Without
// perk cards the character uses FO4's perks, where VATS always lets the player pick a body part.
constexpr bool LimbsUnlocked(bool perkCardsActive, float concentratedBonus)
{
    return !perkCardsActive || concentratedBonus > 0;
}

// BSInputEnableManager::UserEventEnabled / OtherEventEnabled.
constexpr bool InputEnabled(std::uint32_t flags, std::uint32_t cached, std::uint32_t forced)
{
    return (flags & forced) != 0 || (flags & cached) == flags;
}

struct Vec3 {
    float x{}, y{}, z{};
    friend Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
    friend Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
    friend Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
};
inline float Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 Cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float Length(Vec3 a) { return std::sqrt(Dot(a, a)); }
inline std::optional<Vec3> Normalize(Vec3 a)
{
    const auto length = Length(a);
    if (!std::isfinite(length) || length <= 0) return std::nullopt;
    return a * (1 / length);
}

struct Catalog {
    std::vector<itemrules::CurvePoint> luckCriticalCurve;
};

// RealtimeVATS documents are settings only; a later plugin's fields replace an earlier plugin's.
inline Catalog ParseCatalog(const std::vector<b21tfa::catalog::CatalogDocument>& documents)
{
    nlohmann::json json = nlohmann::json::object();
    for (const auto& document : documents) {
        if (document.json.value("version", 0) != 1) throw std::runtime_error("unsupported real-time VATS catalog version");
        b21tfa::catalog::MergeSettings(json, document.json.value("settings", nlohmann::json::object()));
    }
    Catalog catalog;
    for (const auto& point : json.at("luck_critical_charge_curve"))
        catalog.luckCriticalCurve.push_back({point.at("x").get<float>(), point.at("y").get<float>()});
    if (catalog.luckCriticalCurve.empty() || !itemrules::SampleCurve(catalog.luckCriticalCurve, 1))
        throw std::runtime_error("invalid Luck critical charge curve");
    return catalog;
}

// LuckVATSCriticalChargeCurve_DO replaces FO4's Luck x fVATSCriticalChargeMult term.
inline float CriticalReward(float base, float luck, float luckMult, std::span<const itemrules::CurvePoint> luckCurve,
    float weaponBonus, float bonusMult)
{
    const auto curve = luckCurve.empty() ? std::nullopt : itemrules::SampleCurve(luckCurve, luck);
    return base + curve.value_or(luck * luckMult) + weaponBonus * bonusMult;
}

// A part's visibility has a floor (fVATSChanceRaycastVisibilityMininmum) once a ray reaches the target.
inline float PartVisibility(bool partClear, bool targetVisible, float raycastMinimum)
{
    return std::max(targetVisible ? raycastMinimum : 0.0F, partClear ? 1.0F : 0.0F);
}

// The VATS menu adds Concentrated Fire per earlier action on the same limb; the sum is capped at fVATSMaxChance.
inline float FinalChance(float engineChance, float concentratedPercent, unsigned consecutive, float maxChancePercent)
{
    auto chance = std::isfinite(engineChance) ? engineChance : 0.0F;
    if (std::isfinite(concentratedPercent) && concentratedPercent > 0) chance += concentratedPercent * 0.01F * consecutive;
    chance = std::clamp(chance, 0.0F, 1.0F);
    if (std::isfinite(maxChancePercent) && maxChancePercent > 0) chance = std::min(chance, maxChancePercent / 100);
    return chance;
}

// VatsMenuObj::RefreshActions adds (entry point 135 result - 1) for each earlier action on the same limb.
inline float ConcentratedDamage(float entryMult, unsigned previousActions)
{
    if (!std::isfinite(entryMult)) return 1;
    return std::max(0.0F, 1 + (entryMult - 1) * static_cast<float>(previousActions));
}

inline float ShotCost(float actionCost, int roundsPerAction)
{
    if (!std::isfinite(actionCost) || actionCost <= 0) return 0;
    return roundsPerAction > 0 ? actionCost / static_cast<float>(roundsPerAction) : actionCost;
}

inline bool CanPay(float available, float cost) { return std::isfinite(available) && available >= cost; }

inline bool RollHits(float chance, float roll) { return roll < chance; }

struct TargetCandidate {
    std::uint32_t handle{};
    float screenX{}, screenY{};
};

// FO76 VATS follows the actor nearest the crosshair; the current one stays until another is clearly closer.
inline std::optional<std::size_t> PickTarget(std::span<const TargetCandidate> candidates, std::uint32_t current)
{
    std::optional<std::size_t> best, kept;
    float bestOffset{}, keptOffset{};
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const auto offset = std::hypot(candidates[i].screenX - 0.5F, candidates[i].screenY - 0.5F);
        if (!std::isfinite(offset)) continue;
        if (!best || offset < bestOffset) { best = i; bestOffset = offset; }
        if (current && candidates[i].handle == current) { kept = i; keptOffset = offset; }
    }
    return kept && keptOffset <= bestOffset + kTargetStickiness ? kept : best;
}

struct PartCandidate {
    std::uint32_t limb{};
    float chance{};
};

// Without a limb-targeting perk FO76 aims at the body; the previous limb is kept while it remains available.
inline std::optional<std::size_t> PickPart(std::span<const PartCandidate> parts, std::optional<std::uint32_t> current, bool limbsUnlocked)
{
    if (parts.empty()) return std::nullopt;
    const auto find = [&](std::uint32_t limb) -> std::optional<std::size_t> {
        for (std::size_t i = 0; i < parts.size(); ++i) if (parts[i].limb == limb) return i;
        return std::nullopt;
    };
    if (limbsUnlocked && current) if (const auto kept = find(*current)) return kept;
    if (const auto torso = find(kTorso)) return torso;
    return static_cast<std::size_t>(std::max_element(parts.begin(), parts.end(),
        [](const auto& a, const auto& b) { return a.chance < b.chance; }) - parts.begin());
}

inline std::size_t CyclePart(std::size_t count, std::size_t current, int step)
{
    if (!count) return 0;
    const auto size = static_cast<long long>(count);
    return static_cast<std::size_t>(((static_cast<long long>(current) + step) % size + size) % size);
}

// Fast targets move during flight; aim where the limb will be when a projectile of this speed arrives.
inline Vec3 LeadAim(Vec3 origin, Vec3 aim, Vec3 velocity, float projectileSpeed)
{
    const auto distance = Length(aim - origin);
    if (!std::isfinite(projectileSpeed) || projectileSpeed <= 0 || !std::isfinite(distance) || !std::isfinite(Length(velocity)))
        return aim;
    return aim + velocity * (distance / projectileSpeed);
}

// VATS::SetProjectileLaunchData: a miss grazes the nearest edge of the target's bound,
// at most fVATSProjectileMissLimitDeg away from the aim line.
inline Vec3 MissDirection(Vec3 toAim, Vec3 aimPoint, Vec3 boundMin, Vec3 boundMax, float limitDegrees)
{
    const auto axis0 = Normalize(Cross({0, 0, 1}, toAim)).value_or(Vec3{1, 0, 0});
    const auto axis1 = Normalize(Cross(toAim, axis0)).value_or(Vec3{0, 0, 1});
    const std::array axes{axis0, axis1};
    constexpr auto infinity = std::numeric_limits<float>::infinity();
    std::array<float, 2> low{infinity, infinity}, high{-infinity, -infinity};
    for (unsigned corner = 0; corner < 8; ++corner) {
        const Vec3 point{corner & 1 ? boundMax.x : boundMin.x, corner & 2 ? boundMax.y : boundMin.y, corner & 4 ? boundMax.z : boundMin.z};
        for (unsigned i = 0; i < 2; ++i) {
            low[i] = std::min(low[i], Dot(point, axes[i]));
            high[i] = std::max(high[i], Dot(point, axes[i]));
        }
    }
    const auto relative = aimPoint - (boundMin + boundMax) * 0.5F;
    std::array<float, 2> along{}, edge{};
    for (unsigned i = 0; i < 2; ++i) {
        along[i] = Dot(relative, axes[i]);
        edge[i] = (high[i] - low[i]) * 0.5F - std::abs(along[i]);
    }
    const unsigned index = edge[1] <= edge[0] ? 1 : 0;
    auto offset = axes[index] * ((along[index] >= 0 ? 1.0F : -1.0F) * edge[index]);
    const auto distance = Length(toAim), size = Length(offset);
    const auto limit = limitDegrees * 0.017453292F;
    if (distance > 0 && size > 0 && std::atan(size / distance) > limit) offset = offset * (std::tan(limit) * distance / size);
    return toAim + offset;
}

enum class Exit { None, Dead, Holstered, Menu, Aiming, UnsupportedWeapon, TargetLost };

struct Frame {
    bool alive{true};
    bool weaponDrawn{true};
    bool menuOpen{};
    bool aiming{};
    bool supportedWeapon{true};
    bool hasTarget{true};
    float secondsWithoutTarget{};
};

inline Exit ShouldExit(const Frame& frame)
{
    if (!frame.alive) return Exit::Dead;
    if (frame.menuOpen) return Exit::Menu;
    if (!frame.weaponDrawn) return Exit::Holstered;
    if (!frame.supportedWeapon) return Exit::UnsupportedWeapon;
    if (frame.aiming) return Exit::Aiming;
    if (!frame.hasTarget && frame.secondsWithoutTarget >= kTargetLostGraceSeconds) return Exit::TargetLost;
    return Exit::None;
}
}
