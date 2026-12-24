#pragma once
#include "ItemRules.h"
#include <array>

namespace b21tfa::perkpassives {
enum Stat : std::size_t { Health, DamageResistance, EnergyResistance, CarryWeight,
    FireResistance, FrostResistance, PoisonResistance, ActionPoints, RadExposureResistance,
    RadIngestionResistance, ReloadSpeed, ActionPointRate, StatCount };
using Modifiers = std::array<float, StatCount>;
struct Curves {
    std::vector<itemrules::CurvePoint> lifeGiver, firstAid, junkCount, junkLuck;
    std::vector<itemrules::CurvePoint> strongBack, barbarian, refractor, radResistant,
        ironStomach, naturalResistance, thirstQuencher, pharmacist, leadBelly, nerdRage;
};
struct Perks {
    bool lifeGiver{}, firstAid{}, junkShield{}, strongBack{}, barbarian{}, refractor{},
        radResistant{}, ironStomach{}, naturalResistance{}, thirstQuencher{}, pharmacist{}, leadBelly{}, nerdRage{};
};
struct Bonuses { Modifiers modifiers{}; float stimpak{1}, radaway{1}; };

inline Bonuses Calculate(const Curves& curves, const Perks& perks,
    float endurance, float intelligence, float luck, float junkCount,
    float strength = 0, float perception = 0, bool diseased = false, bool unarmored = false, float healthRatio = 1)
{
    Bonuses result;
    if (perks.lifeGiver)
        result.modifiers[Health] = itemrules::SampleCurve(curves.lifeGiver, endurance).value_or(0);
    if (perks.firstAid)
        result.stimpak += itemrules::SampleCurve(curves.firstAid, intelligence).value_or(0) / 100;
    if (perks.pharmacist)
        result.radaway += itemrules::SampleCurve(curves.pharmacist, intelligence).value_or(0) / 100;
    if (perks.junkShield) {
        const auto count = itemrules::SampleCurve(curves.junkCount, junkCount);
        const auto scale = itemrules::SampleCurve(curves.junkLuck, luck);
        if (count && scale) {
            result.modifiers[DamageResistance] = *count * *scale;
            result.modifiers[EnergyResistance] = result.modifiers[DamageResistance];
        }
    }
    if (perks.strongBack)
        result.modifiers[CarryWeight] += itemrules::SampleCurve(curves.strongBack, strength).value_or(0);
    if (perks.barbarian)
        result.modifiers[DamageResistance] += itemrules::SampleCurve(curves.barbarian, strength).value_or(0) * (unarmored ? 2 : 1);
    if (perks.refractor)
        result.modifiers[EnergyResistance] += itemrules::SampleCurve(curves.refractor, perception).value_or(0);
    if (perks.radResistant)
        result.modifiers[RadExposureResistance] += itemrules::SampleCurve(curves.radResistant, endurance).value_or(0);
    if (perks.leadBelly)
        result.modifiers[RadIngestionResistance] += itemrules::SampleCurve(curves.leadBelly, endurance).value_or(0);
    if (perks.nerdRage)
        result.modifiers[ActionPointRate] += itemrules::SampleCurve(curves.nerdRage, healthRatio).value_or(0);
    if (!diseased) {
        if (perks.ironStomach) {
            const auto value = itemrules::SampleCurve(curves.ironStomach, endurance).value_or(0);
            result.modifiers[DamageResistance] += value;
            result.modifiers[EnergyResistance] += value;
        }
        if (perks.naturalResistance) {
            const auto value = itemrules::SampleCurve(curves.naturalResistance, endurance).value_or(0);
            result.modifiers[FireResistance] += value;
            result.modifiers[FrostResistance] += value;
            result.modifiers[PoisonResistance] += value;
        }
        if (perks.thirstQuencher)
            result.modifiers[ActionPoints] += itemrules::SampleCurve(curves.thirstQuencher, endurance).value_or(0);
    }
    return result;
}

inline bool ValidModifiers(const Modifiers& values)
{
    for (const auto value : values) if (!std::isfinite(value) || value < 0 || value > 1000000) return false;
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
