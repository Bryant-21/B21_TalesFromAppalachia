#pragma once

#include <algorithm>
#include <cmath>

// FO76 adventure-mode hunger/thirst, for FO4 outside Survival. Needs are FO76's SURV_Hunger /
// SURV_Thirst deficits: 0 is Fully Fed/Hydrated, the maximum is Hungry/Thirsty.
namespace b21tfa::sustenance {

inline constexpr float kHungerMax = 7200;  // SURV_HungerThreshold_5_Max
inline constexpr float kThirstMax = 3600;  // SURV_ThirstThreshold_5_Max
inline constexpr float kDrainPerSecond = 1;

// FO4 Survival fills pools by item value: starving is -256, severely dehydrated -180
// (HC_ManagerScript iFoodPoolStarvingAmount / iDrinkPoolSeverelyDehydratedAmount).
inline constexpr float kHungerPerPoolUnit = kHungerMax / 256;
inline constexpr float kThirstPerPoolUnit = kThirstMax / 180;
inline constexpr float kIncreasesHungerCostMult = 0.65F;
inline constexpr float kIncreasesThirstCostMult = 0.5F;
inline constexpr float kNukaFoodCostMult = 0.2F;
inline constexpr float kNukaThirstCostMult = 0.4F;

struct Needs {
    float hunger{};
    float thirst{};
};

// Positive values feed/hydrate (lower the deficit).
struct Change {
    float hunger{};
    float thirst{};
};

struct Item {
    bool fo76{};  // carries SURV_Food_Effect / SURV_Drink_Effect / chem thirst: FO76 values only
    float fo76Food{};
    float fo76Drink{};
    float fo76ThirstCost{};
    int value{};
    bool food{};
    bool increasesHunger{};
    bool quenchesThirst{};
    bool increasesThirst{};
    bool nukaCola{};
};

inline float Clamp(float value, float maximum) { return std::clamp(value, 0.0F, maximum); }

inline Needs Drain(Needs needs, float seconds, float scale)
{
    const auto drained = seconds * kDrainPerSecond * scale;
    return {Clamp(needs.hunger + drained, kHungerMax), Clamp(needs.thirst + drained, kThirstMax)};
}

inline Needs Apply(Needs needs, Change change)
{
    return {Clamp(needs.hunger - change.hunger, kHungerMax), Clamp(needs.thirst - change.thirst, kThirstMax)};
}

inline float Fraction(float deficit, float maximum) { return 1 - Clamp(deficit, maximum) / maximum; }

// Mirrors HC_ManagerScript::ProcessSingleFoodItem for FO4 records, including its rounding.
inline Change Evaluate(const Item& item, float foodScale)
{
    if (item.fo76) return {item.fo76Food * foodScale, item.fo76Drink - item.fo76ThirstCost};
    const auto cost = static_cast<float>(item.value);
    Change pool;
    if (item.food) pool.hunger = cost * foodScale;
    else if (item.increasesHunger) pool.hunger = std::floor(-cost * kIncreasesHungerCostMult);
    if (item.quenchesThirst) pool.thirst = cost;
    else if (item.increasesThirst) pool.thirst = std::floor(-cost * kIncreasesThirstCostMult);
    if (item.nukaCola) {
        pool.hunger += std::floor(-cost * kNukaFoodCostMult);
        pool.thirst += std::floor(cost * kNukaThirstCostMult);
    }
    return {pool.hunger * kHungerPerPoolUnit, pool.thirst * kThirstPerPoolUnit};
}

}
