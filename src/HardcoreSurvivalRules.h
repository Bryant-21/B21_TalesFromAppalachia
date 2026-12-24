#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>

// Corrections Tales applies to FO4 Survival's Hardcore:HC_ManagerScript after vanilla has run, in place of the
// whole-script override it used to ship. No engine types: the adapter is HardcoreSurvival.cpp.
namespace b21tfa::hardcore {

// HC_ManagerScript.FoodItems is a FIFO: OnItemEquipped appends, ProcessFoodItems removes the front item once it is
// fully processed. Returns how many front items finished between two reads (the fewest that explain `after`).
template <class T>
std::size_t RemovedFromFront(std::span<const T> before, std::span<const T> after)
{
    for (std::size_t removed = 0; removed < before.size(); ++removed) {
        const auto rest = before.subspan(removed);
        if (rest.size() <= after.size() && std::equal(rest.begin(), rest.end(), after.begin())) return removed;
    }
    return before.size();
}

enum class FoodFix { None, Undo, Extra };

// PlayerMutations' food scale: 0 for a rejected meal (Carnivore eating plants, Herbivore eating meat), 2 or 2.5 for a
// matching one, 1 otherwise. shortcut: 0 < scale < 1 keeps vanilla's full gain; FoodScale never returns it, add a
// partial undo if it ever does.
inline FoodFix ClassifyFood(float scale)
{
    if (!std::isfinite(scale)) return FoodFix::None;
    if (scale <= 0) return FoodFix::Undo;
    return scale > 1 ? FoodFix::Extra : FoodFix::None;
}

// Vanilla already added the item value once; the old patch added value * scale.
inline float ExtraFood(float scale, int value) { return (scale - 1) * static_cast<float>(value); }

struct Drain {
    int food{}, drink{};
    float foodRemainder{}, drinkRemainder{};
};

// The drain the old HandleSustenanceTimer patch applied: Speed Demon scales both needs; CAMP perk cards (0 < camp < 1)
// slow them further and carry the fractional point to the next tick. Without CAMP slowing, food rounds down and drink
// rounds up, as the patch's Math.Ceiling(-food) / Math.Floor(-drink) did.
inline Drain PatchedDrain(int foodCost, int drinkCost, int ticks, float mutation, float camp, float foodRemainder,
    float drinkRemainder)
{
    if (!(camp > 0 && camp <= 1)) camp = 1;
    const auto food = static_cast<float>(foodCost * ticks) * mutation;
    const auto drink = static_cast<float>(drinkCost * ticks) * mutation;
    if (camp == 1) return {static_cast<int>(std::floor(food)), static_cast<int>(std::ceil(drink)), foodRemainder, drinkRemainder};
    const auto slowedFood = food * camp + foodRemainder, slowedDrink = drink * camp + drinkRemainder;
    const auto wholeFood = std::floor(slowedFood), wholeDrink = std::floor(slowedDrink);
    return {static_cast<int>(wholeFood), static_cast<int>(wholeDrink), slowedFood - wholeFood, slowedDrink - wholeDrink};
}

struct Tick {
    int ticks{};
    float daysPerTick{};
};

// HandleSustenanceTimer ticks only once GameDaysPassed reaches NextSustenanceTickDay, and then sets it to
// GameDaysPassed + one tick (1 / SustenanceTickWhileSleepingMult ticks' worth after sleep). Recognises that write
// from the previous and current values and recovers vanilla's tick count. A first call (previous 0) is not a tick.
inline std::optional<Tick> DetectTick(float lastNext, float next, float now, float hoursPerTick, float sleepMult)
{
    constexpr float kSlack = 1.0F / (24 * 60);
    if (lastNext <= 0 || next <= lastNext + kSlack || lastNext > now + kSlack || !(hoursPerTick > 0)) return std::nullopt;
    const float awake = hoursPerTick / 24, asleep = sleepMult > 0 && sleepMult <= 1 ? awake / sleepMult : awake;
    const float gap = next - now;
    const float perTick = gap > (awake + asleep) / 2 ? asleep : awake;
    if (gap > perTick + kSlack) return std::nullopt;
    const auto ticks = static_cast<int>(std::floor((next - lastNext) / perTick + 1e-3F));
    if (ticks < 1) return std::nullopt;
    return Tick{ticks, perTick};
}

struct Pool {
    int pool{}, reqs{};
};

// Gives back the points a vanilla tick drained beyond the scaled drain. The top tier keeps vanilla's cap of 0 on the
// pool and leaves its requirement floor alone; at the bottom tier vanilla pins the pool, so nothing is given back.
inline Pool Refund(Pool needs, int points, bool topTier, bool bottomTier)
{
    if (points <= 0 || bottomTier) return needs;
    if (topTier) return {std::min(0, needs.pool + points), needs.reqs};
    return {needs.pool + points, needs.reqs + points};
}

// RollForDisease's chance is DiseaseRiskPool * ImmunodeficiencyMult, so scaling the multiplier scales the roll exactly.
inline float VaccinatedImmunodeficiency(float base, float riskMultiplier)
{
    return base * (std::isfinite(riskMultiplier) ? std::clamp(riskMultiplier, 0.0F, 1.0F) : 1.0F);
}
}
