#pragma once
#include "ItemRules.h"
#include <array>

namespace b21tfa::teamperks {
enum Stat : std::size_t { Strength, Perception, Endurance, Charisma, Intelligence, Agility, Luck,
    DamageResistance, EnergyResistance, Speed, APRegen, StatCount };
using Modifiers = std::array<float, StatCount>;
struct Curves {
    std::vector<itemrules::CurvePoint> inspirational, bodyguards, healer, loneDamage, loneAP;
};
struct Perks {
    bool inspirational{}, bodyguards{}, healer{}, lone{};
    unsigned magnetic{}, squad{}, united{};
};
struct Bonuses {
    Modifiers modifiers{};
    float xp{1}, incomingDamage{1}, healing{};
};

inline Bonuses Calculate(const Curves& curves, const Perks& perks, std::size_t teammates,
    bool ghoulTeammate, bool playerGhoul, bool sprinting, float charismaWithoutOwned)
{
    Bonuses result;
    const auto count = std::min<std::size_t>(teammates, 3);
    if (playerGhoul && ghoulTeammate && count && perks.united <= 3)
        for (std::size_t i = Strength; i <= Luck; ++i) result.modifiers[i] = float(perks.united);
    if (count && perks.magnetic <= 2) result.modifiers[Charisma] += float(perks.magnetic * count);
    const float charisma = charismaWithoutOwned + result.modifiers[Charisma];
    if (count) {
        if (perks.inspirational) result.xp += itemrules::SampleCurve(curves.inspirational, charisma).value_or(0) / 100;
        if (perks.bodyguards) {
            result.modifiers[DamageResistance] = itemrules::SampleCurve(curves.bodyguards, charisma).value_or(0) * float(count);
            result.modifiers[EnergyResistance] = result.modifiers[DamageResistance];
        }
        if (perks.squad <= 2 && !sprinting) result.modifiers[Speed] = 10.0F * perks.squad;
        if (perks.healer) result.healing = itemrules::SampleCurve(curves.healer, charisma).value_or(0);
    } else if (perks.lone) {
        result.incomingDamage = itemrules::SampleCurve(curves.loneDamage, charisma).value_or(1);
        result.modifiers[APRegen] = itemrules::SampleCurve(curves.loneAP, charisma).value_or(0);
    }
    return result;
}

inline bool ValidModifiers(const Modifiers& values)
{
    for (const auto value : values) if (!std::isfinite(value) || value < 0 || value > 10000) return false;
    return true;
}

template<class Apply>
void Reconcile(Modifiers& applied, const Modifiers& desired, Apply&& apply)
{
    for (std::size_t i = 0; i < applied.size(); ++i) {
        const float delta = desired[i] - applied[i];
        if (delta != 0) apply(i, delta);
    }
    applied = desired;
}
}
