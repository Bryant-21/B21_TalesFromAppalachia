#pragma once

#include <algorithm>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "LeveledListCatalog.h"

namespace b21tfa::leveled {

class Random {
public:
    virtual ~Random() = default;
    virtual int Integer(int minimum, int maximumExclusive) = 0;
    virtual float Unit() = 0;  // [0, 1)
};

class RollHost {
public:
    virtual ~RollHost() = default;
    // List conditions are evaluated only for a roll made for a ref.
    virtual bool HasSubject() const = 0;
    virtual bool Passes(std::span<const Condition> conditions) = 0;
    virtual std::optional<float> Global(const std::string& key) = 0;
    // Once per roll whose list conditions and chance-none passed. Returns the level the
    // entries are chosen at; the engine applies keyword chances and epic here.
    virtual std::uint16_t ListPassed(const List& list, std::uint16_t level) = 0;
};

struct Pick {
    const Entry* entry{};
    std::string form;  // the entry's form, or its delegate list
    std::uint16_t quantity{1};
};

struct RollResult {
    std::vector<Pick> picks;
    std::uint16_t multiplier{1};  // everything but each-in-count is multiplied by the request count
    std::uint8_t maxCount{};      // use-all: emitted objects stop here (EmitUseAll); 0 = no limit
};

// Use-all stops once the emitted objects reach `maxCount` (0: no limit), child-list expansions
// included, and trims the extra. `emit` emits one pick and returns the total emitted so far; the
// result is how many emitted objects to keep.
template <class EmitFn>
std::size_t EmitUseAll(std::span<const Pick> picks, std::uint8_t maxCount, EmitFn emit)
{
    std::size_t total{};
    for (const auto& pick : picks) {
        total = emit(pick);
        if (maxCount && total >= maxCount) return maxCount;
    }
    return total;
}

// FO4's TESLeveledList::LeveledListAllBelowForce.
enum class Force : std::int32_t { Never = -1, Default = 0, Always = 1, ShiftUp = 2 };

enum Feature : std::uint32_t {
    kFeatureListChanceNone = 1u << 0,
    kFeatureListConditions = 1u << 1,
    kFeatureLevelBands = 1u << 2,
    kFeatureMaxCount = 1u << 3,
    kFeatureShiftUp = 1u << 4,
    kFeatureCurves = 1u << 5,
    kFeatureGlobals = 1u << 6,
    kFeatureEachInCount = 1u << 7,
    kFeatureUseAll = 1u << 8,
    kFeatureUnknownFlags = 1u << 9,
};

// Features the roll does not cover. A list using one rolls through FO4, as does one with a flag
// outside flags::kKnown.
inline constexpr std::uint32_t kUnverifiedFeatures = kFeatureUnknownFlags;

inline std::uint32_t FeaturesOf(const List& list)
{
    std::uint32_t features{};
    const auto parts = [&](const Value& value) {
        if (!value.global.empty()) features |= kFeatureGlobals;
        if (!value.curve.empty()) features |= kFeatureCurves;
        return !value.global.empty() || !value.curve.empty();
    };
    if (parts(list.chanceNone) || list.chanceNone.value != 0) features |= kFeatureListChanceNone;
    if (parts(list.maxCount) || list.maxCount.value != 0) features |= kFeatureMaxCount;
    if (!list.conditions.empty()) features |= kFeatureListConditions;
    if (list.flags & flags::kShiftUp) features |= kFeatureShiftUp;
    if (list.flags & flags::kEachInCount) features |= kFeatureEachInCount;
    if (list.flags & flags::kUseAll) features |= kFeatureUseAll;
    if (list.flags & ~(flags::kKnown | flags::kIgnored)) features |= kFeatureUnknownFlags;
    for (const auto& entry : list.entries) {
        if (parts(entry.level) || entry.level.value > 1) features |= kFeatureLevelBands;
        parts(entry.count);
        parts(entry.chanceNone);
    }
    return features;
}

// 0x08 disables the actor whose own template rolled empty: the outermost LVLN roll that
// CalculateCurrentFormListForRef makes for it. Other rolls with an actor subject (PlaceAtMe's
// placer, Tales' own rolls for the player) never qualify.
inline bool DisablesSubjectWhenEmpty(const List& list, int depth, bool templateRoll, bool subjectIsPlayer)
{
    return (list.flags & flags::kDisableIfNothing) && list.signature == "LVLN" && depth == 1 && templateRoll &&
           !subjectIsPlayer;
}

// The roll SeventySix's leveled lists were authored for.
class Roller {
public:
    using LevelOf = std::function<std::uint16_t(const Entry&)>;

    Roller(const Catalog& catalog, RollHost& host, Random& random) : catalog_(catalog), host_(host), random_(random) {}

    RollResult Roll(const List& list, std::uint16_t level, std::uint16_t count, Force force = Force::Default)
    {
        RollResult result;
        if (count == 0) return result;
        level = std::max<std::uint16_t>(level, 1);
        if (host_.HasSubject() && !host_.Passes(list.conditions)) return result;
        if (list.flags & flags::kEachInCount) {
            // Each pick is a whole CalculateCurrentForm, so chance-none and epic roll every time.
            for (std::uint16_t i = 0; i < count; ++i)
                if (const auto* entry = Single(list, level, force)) result.picks.push_back(Emit(*entry));
        } else if (list.flags & flags::kUseAll) {
            if (ListChanceNone(list)) return result;
            for (const auto* entry : UseAll(list, host_.ListPassed(list, level))) result.picks.push_back(Emit(*entry));
            result.multiplier = count;
            result.maxCount = Byte(Resolve(list.maxCount));
        } else {
            if (const auto* entry = Single(list, level, force)) result.picks.push_back(Emit(*entry));
            result.multiplier = count;
        }
        return result;
    }

    // The curve's input is the global's value, else the literal; a missing curve gives the literal.
    float Resolve(const Value& value) const
    {
        auto input = value.value;
        if (!value.global.empty())
            if (const auto global = host_.Global(value.global)) input = *global;
        if (value.curve.empty()) return input;
        const auto curve = catalog_.curves.find(value.curve);
        return curve == catalog_.curves.end() ? value.value : CurveAt(curve->second, input);
    }

    // A chance is truncated to a byte and capped at 100, as in FishingSelection.h.
    static unsigned Chance(float value) { return std::min(100u, static_cast<unsigned>(Byte(value))); }

    // LVIV 0 still yields one, as in FishingSelection.h.
    static std::uint16_t Quantity(float value)
    {
        if (!(value >= 1)) return 1;
        return static_cast<std::uint16_t>(std::min(value, 65535.0f));
    }

    // The entry order: each entry goes in at the first probed `mid` with
    // `level <= sorted[mid]`; the search never lowers its upper bound, so a lower level can land
    // after a higher one. 0x40 and 0x200 keep record order.
    static std::vector<const Entry*> EntryOrder(const List& list, const LevelOf& levelOf)
    {
        std::vector<const Entry*> order;
        std::vector<std::uint16_t> levels;
        const bool recordOrder = (list.flags & (flags::kFirstMatch | flags::kWeighted)) != 0;
        for (const auto& entry : list.entries) {
            const auto level = levelOf(entry);
            auto at = order.size();
            if (!recordOrder && !order.empty()) {
                const auto high = order.size() - 1;
                std::size_t low{};
                std::optional<std::size_t> found;
                while (!found && low <= high) {
                    const auto mid = low + (high - low) / 2;
                    if (level <= levels[mid])
                        found = mid;
                    else
                        low = mid + 1;
                }
                at = found.value_or(low);
            }
            order.insert(order.begin() + static_cast<std::ptrdiff_t>(at), &entry);
            levels.insert(levels.begin() + static_cast<std::ptrdiff_t>(at), level);
        }
        return order;
    }

private:
    static std::uint8_t Byte(float value)
    {
        if (!(value > 0)) return 0;
        return static_cast<std::uint8_t>(static_cast<std::uint32_t>(std::min(value, 16777215.0f)) & 255u);
    }

    std::uint16_t Level(const Entry& entry) const
    {
        const auto value = Resolve(entry.level);
        return value > 0 ? static_cast<std::uint16_t>(std::min(value, 65535.0f)) : 0;
    }

    bool ListChanceNone(const List& list)
    {
        const auto chance = Chance(Resolve(list.chanceNone));
        return chance != 0 && static_cast<unsigned>(random_.Integer(0, 100)) < chance;
    }

    const Entry* Single(const List& list, std::uint16_t level, Force force)
    {
        if (ListChanceNone(list)) return nullptr;
        const auto candidates = Candidates(list, host_.ListPassed(list, level), force);
        if (candidates.empty()) return nullptr;
        return (list.flags & flags::kWeighted) ? Weighted(candidates) : Uniform(candidates);
    }

    // A higher band clears the candidates before its own conditions run, and an entry above the
    // roll level ends the scan. 0x40 stops at the first candidate.
    std::vector<const Entry*> Candidates(const List& list, std::uint16_t rollLevel, Force force)
    {
        const bool allLevels =
            force == Force::Always || (force == Force::Default && (list.flags & flags::kAllLevels) != 0);
        bool shift = force == Force::ShiftUp && (list.flags & flags::kShiftUp) != 0;
        int level = rollLevel;
        int baseline = allLevels ? -1 : level;
        int band{};
        bool reached{};
        std::vector<const Entry*> out;
        for (const auto* entry : EntryOrder(list, [this](const Entry& e) { return Level(e); })) {
            const int entryLevel = Level(*entry);
            if (entryLevel > level) {
                if (!shift) break;
                // Force 2 turns all-levels off, so a shift always restarts the band.
                out.clear();
                band = 0;
                baseline = level = entryLevel;
                shift = false;
            }
            if (entryLevel > band && (band == 0 || !reached)) {
                if (entryLevel >= baseline) reached = true;
                band = entryLevel;
                if (!allLevels) out.clear();
            }
            if (host_.Passes(entry->conditions)) out.push_back(entry);
            if ((list.flags & flags::kFirstMatch) && !out.empty()) break;
        }
        return out;
    }

    const Entry* Uniform(std::span<const Entry* const> candidates)
    {
        const auto* entry = candidates[static_cast<std::size_t>(random_.Integer(0, static_cast<int>(candidates.size())))];
        const auto chance = Chance(Resolve(entry->chanceNone));
        if (chance && static_cast<unsigned>(random_.Integer(0, 100)) <= chance) return nullptr;
        return entry;
    }

    std::uint32_t Weight(const Entry& entry) const
    {
        const auto value = Resolve(entry.chanceNone);
        return value > 0 ? static_cast<std::uint32_t>(std::min(value, 65535.0f)) : 0;
    }

    // 0x200: LVOV is the weight and the upper boundary belongs to the earlier entry,
    // as in FishingSelection.h.
    const Entry* Weighted(std::span<const Entry* const> candidates)
    {
        std::uint32_t total{};
        for (const auto* entry : candidates) total += Weight(*entry);
        const auto roll = static_cast<std::uint32_t>(random_.Unit() * static_cast<float>(total));
        std::uint32_t cumulative{};
        for (const auto* entry : candidates) {
            cumulative += Weight(*entry);
            if (roll <= cumulative) return entry;
        }
        return nullptr;
    }

    // Use-all walks the record, not the sorted order: level, chance-none, then conditions.
    // Max count applies to the emitted objects (EmitUseAll).
    std::vector<const Entry*> UseAll(const List& list, std::uint16_t level)
    {
        std::vector<const Entry*> out;
        for (const auto& entry : list.entries) {
            if (Level(entry) > level) continue;
            const auto chance = Chance(Resolve(entry.chanceNone));
            if (chance && static_cast<unsigned>(random_.Integer(0, 100)) <= chance) continue;
            if (!host_.Passes(entry.conditions)) continue;
            out.push_back(&entry);
        }
        return out;
    }

    Pick Emit(const Entry& entry) const
    {
        Pick pick{&entry, entry.form, Quantity(Resolve(entry.count))};
        if (const auto delegate = catalog_.delegates.find(entry.form); delegate != catalog_.delegates.end())
            pick.form = delegate->second;
        return pick;
    }

    const Catalog& catalog_;
    RollHost& host_;
    Random& random_;
};

}
