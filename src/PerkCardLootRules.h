#pragma once

#include "ItemRules.h"
#include <map>
#include <set>
#include <string>

namespace b21tfa::perkloot {
struct Match {
    std::string form;
    bool keyword{true};
};
struct Entry {
    float luckAtLeast{0}, luckBelow{100000}, chance{1}, value{};
    bool multiply{};
    std::vector<itemrules::CurvePoint> curve;
    std::vector<Match> items;
    std::vector<std::string> actors;
};
using Ranks = std::vector<std::vector<Entry>>;
using Cards = std::map<std::string, Ranks>;

inline std::uint32_t ExtraCount(const Entry& entry, float luck, std::uint32_t count, float roll)
{
    if (!count || !std::isfinite(luck) || luck < entry.luckAtLeast || luck >= entry.luckBelow ||
        !std::isfinite(roll) || roll < 0 || roll > entry.chance) return 0;
    const auto value = entry.curve.empty() ? std::optional{entry.value} : itemrules::SampleCurve(entry.curve, luck);
    if (!value || !std::isfinite(*value) || *value < 0) return 0;
    const double extra = entry.multiply ? double(count) * std::max(0.0F, *value - 1) : *value;
    if (extra > 1000000) return 0;
    return static_cast<std::uint32_t>(extra);
}

template<class HasItemKeyword, class IsItem, class HasActorKeyword>
bool Matches(const Entry& entry, HasItemKeyword&& itemKeyword, IsItem&& item, HasActorKeyword&& actorKeyword)
{
    if (!entry.items.empty() && !std::ranges::any_of(entry.items, [&](const Match& match) {
        return match.keyword ? itemKeyword(match.form) : item(match.form);
    })) return false;
    return std::ranges::all_of(entry.actors, actorKeyword);
}

struct Receipts {
    std::set<std::uint32_t> inspected;
    bool Begin(std::uint32_t reference) { return reference && inspected.insert(reference).second; }
    void Reset(std::uint32_t reference) { inspected.erase(reference); }
};
}
