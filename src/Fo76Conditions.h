#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include "LeveledListCatalog.h"

namespace b21tfa::leveled {

enum class Kind { Native, Provider, Fixed, Unsupported };

struct FunctionRule {
    Kind kind{Kind::Unsupported};
    std::uint16_t fo4Function{};
    std::optional<std::uint32_t> fo4Param1;  // a Fallout4.esm FormID that replaces parameter 1
    float fixed{};
};

// FO76 condition function -> how Tales answers it. Mirrors the converter's table;
// an id not listed is not answered (the list rolls through FO4).
inline FunctionRule ClassifyFunction(std::uint16_t function)
{
    switch (function) {
    case 1: case 5: case 14: case 47: case 58: case 65: case 69: case 70: case 72: case 74: case 77: case 80:
    case 149: case 170: case 182: case 300: case 359: case 448: case 543: case 560: case 561: case 562:
    case 563: case 565: case 682: case 788:
        return {Kind::Native, function};
    case 833: case 917: return {Kind::Native, 59};
    case 856: case 876: case 5004: return {Kind::Native, 56};
    case 844: return {Kind::Native, 359};
    case 276: return {Kind::Native, 300};
    case 10016: return {Kind::Native, 682};
    case 854: return {Kind::Native, 214};
    case 865: return {Kind::Native, 149};  // FO4 has one sky, so any loaded ref's weather is the current one
    case 828: case 837: return {Kind::Native, 72, 0x000007};
    case 579: case 737: case 765: case 846: case 8007: case 849: case 853: case 857: case 875: case 906: case 938:
    case 5002: case 10017: case 940: case 941:
        return {Kind::Provider};
    case 916: case 11001: case 5006: return {Kind::Fixed, 0, std::nullopt, 0.0f};
    case 10013: return {Kind::Fixed, 0, std::nullopt, 0.0f};
    // Fishing-only context, answered as fishing does outside a cast: Tales has no CAMP weather
    // station (936 its keywords, 5007 its presence), and no bait is in use (8005).
    case 936: case 5007: case 8005: return {Kind::Fixed, 0, std::nullopt, 0.0f};
    case 859: case 915: return {Kind::Fixed, 0, std::nullopt, 1.0f};
    // GetWorldType: 1 is the Adventure world.
    case 898: return {Kind::Fixed, 0, std::nullopt, 1.0f};
    default: return {};
    }
}

// As ClassifyFunction, except where the data left a form parameter empty (a bare null in the
// catalog; a mapping gap keeps its source key): that answers a fixed value.
inline FunctionRule RuleFor(const Condition& condition)
{
    // 149 takes a region too: the weather of that region.
    if (condition.function == 149 && condition.params[1] && condition.params[1]->isForm) return {Kind::Provider};
    if (!condition.params[0]) {
        switch (condition.function) {
        case 72: case 359: case 853: return {Kind::Fixed, 0, std::nullopt, 0.0f};
        case 74: return {Kind::Fixed, 0, std::nullopt, -1.0f};
        default: break;
        }
    }
    return ClassifyFunction(condition.function);
}

// Answers fixed by the run-on alone. A Players run-on needs
// the roll's quest instance, which a list without DIQO never has; an instance owner needs a subject.
inline std::optional<bool> RunOnShortCircuit(RunOn runOn, bool hasSubject)
{
    if (runOn == RunOn::Players) return false;
    if (runOn == RunOn::InstanceOwner && !hasSubject) return false;
    return std::nullopt;
}

inline bool Compare(Op op, float left, float right)
{
    switch (op) {
    case Op::Equal: return left == right;
    case Op::NotEqual: return left != right;
    case Op::Greater: return left > right;
    case Op::GreaterOrEqual: return left >= right;
    case Op::Less: return left < right;
    case Op::LessOrEqual: return left <= right;
    }
    return false;
}

// GetIsInRegion's area test on x/y (even-odd) over the region's points.
inline bool PointInPolygon(std::span<const Point> polygon, float x, float y)
{
    bool inside{};
    for (std::size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) {
        const auto [xi, yi] = polygon[i];
        const auto [xj, yj] = polygon[j];
        if ((yi > y) != (yj > y) && x < (xj - xi) * (y - yi) / (yj - yi) + xi) inside = !inside;
    }
    return inside;
}

// Evaluates an FO76 condition chain. OR binds tighter than AND: a run of OR-flagged items
// ends at the first item without the flag and passes when any member passes, and a passed
// group skips its remaining members (as in FishingConditions.h). 875 recurses into
// the catalog's condition forms here so every caller shares one cycle guard.
class ConditionEvaluator {
public:
    // Answers one condition, comparison included; nullopt when it can't be answered. `swapped`:
    // the roll's subject and target trade places, as an 875 run on the target binds its form.
    using Test = std::function<std::optional<bool>(const Condition&, bool swapped)>;

    ConditionEvaluator(const Catalog& catalog, Test test) : catalog_(catalog), test_(std::move(test)) {}

    bool Evaluate(std::span<const Condition> conditions)
    {
        bool group{};
        for (const auto& condition : conditions) {
            if (!group) group = Answer(condition);
            if (!condition.orNext) {
                if (!group) return false;
                group = false;
            }
        }
        return conditions.empty() || !conditions.back().orNext || group;
    }

    bool Unsupported() const { return unsupported_; }

private:
    bool Answer(const Condition& condition)
    {
        const auto result = condition.function == 875 ? ConditionForm(condition) : test_(condition, swapped_);
        if (!result) unsupported_ = true;
        return result.value_or(false);
    }

    std::optional<bool> ConditionForm(const Condition& condition)
    {
        const auto& param = condition.params[0];
        if (!param || !param->isForm) return std::nullopt;
        const auto found = catalog_.conditionForms.find(param->source);
        if (found == catalog_.conditionForms.end() || !active_.insert(param->source).second) return std::nullopt;
        // The form's items run on the outer condition's run-on ref, the other ref as their target.
        const bool outer = swapped_;
        swapped_ = outer != (condition.runOn == RunOn::Target) != condition.swap;
        const bool passed = Evaluate(found->second);
        swapped_ = outer;
        active_.erase(param->source);
        return Compare(condition.op, passed ? 1.0f : 0.0f, condition.value);
    }

    const Catalog& catalog_;
    Test test_;
    std::unordered_set<std::string> active_;
    bool swapped_{};
    bool unsupported_{};
};

// 938's CHAL as a SeventySix object id. The catalog stores it as a raw FO76 FormID (BACUP's
// form-parameter table lacks 938); SeventySix.esm has no masters, so that FormID's top byte is 0.
inline std::optional<std::uint32_t> ChallengeParam(const Param& param)
{
    if (param.isForm) {
        const auto split = SplitKey(param.source);
        return split ? std::optional<std::uint32_t>{split->second} : std::nullopt;
    }
    if (!param.raw || param.raw >> 24) return std::nullopt;
    return param.raw;
}

// 846 GetActorValueForCurrentLocation reading SQ_VerdantSeasonAV (SeventySix 00129D), which nothing
// sets on a region location here. Other location AVs (ESS chances, resources)
// need a per-location store Tales doesn't have.
inline bool VerdantSeasonParam(const Param& param)
{
    constexpr std::uint32_t kVerdantSeasonAV = 0x129D;
    if (!param.isForm) return param.raw == kVerdantSeasonAV;
    const auto split = SplitKey(param.source);
    return split && split->second == kVerdantSeasonAV;
}

// Providers whose answer needs a parameter that the catalog may not have mapped.
inline bool ProviderParamsResolved(const Condition& condition, const Catalog& catalog)
{
    const auto& param = condition.params[0];
    const bool form = param && param->isForm;
    switch (condition.function) {
    case 938:
        return param && ChallengeParam(*param).has_value();
    case 846:
        return param && VerdantSeasonParam(*param);
    case 149: {
        const auto& region = condition.params[1];
        const auto found = region ? catalog.regions.find(region->source) : catalog.regions.end();
        return form && param->form.has_value() && found != catalog.regions.end() && !found->second.world.empty() &&
               !found->second.polygons.empty();
    }
    case 579: case 8007: case 853: case 857:
        return form && param->form.has_value();
    case 737:  // FO4 weathers have no keywords; the FO76 keyword is matched by its source id
    case 906:  // Tales challenges are keyed by FO76 object id
        return form && SplitKey(param->source).has_value();
    case 849: {
        if (!form) return false;
        const auto region = catalog.regions.find(param->source);
        if (region == catalog.regions.end()) return false;
        // A nuke region's area is its silo's live blast zone, matched by the region form.
        if (region->second.nuke) return param->form.has_value();
        return !region->second.world.empty() && !region->second.polygons.empty();
    }
    case 875:
        return form && catalog.conditionForms.contains(param->source) &&
               (condition.runOn == RunOn::Subject || condition.runOn == RunOn::Target) && condition.global.empty();
    default:
        return true;
    }
}

// FO76 function ids in a list, and in the condition forms it reaches through 875, that
// Tales can't answer as FO76 does. A non-empty result rolls the list through FO4.
inline std::vector<std::uint16_t> UnsupportedFunctions(const List& list, const Catalog& catalog)
{
    std::set<std::uint16_t> out;
    std::unordered_set<std::string> visiting;
    std::function<void(const std::vector<Condition>&)> walk = [&](const std::vector<Condition>& conditions) {
        for (const auto& condition : conditions) {
            const auto rule = RuleFor(condition);
            if (condition.unresolved || condition.unsupportedFlags || condition.runOn == RunOn::Unsupported ||
                (condition.runOn == RunOn::Players && !list.quest.empty()) ||
                rule.kind == Kind::Unsupported ||
                (rule.kind == Kind::Provider && !ProviderParamsResolved(condition, catalog))) {
                out.insert(condition.function);
                continue;
            }
            if (condition.function != 875) continue;
            const auto& source = condition.params[0]->source;
            if (!visiting.insert(source).second) {
                out.insert(875);
                continue;
            }
            walk(catalog.conditionForms.at(source));
            visiting.erase(source);
        }
    };
    walk(list.conditions);
    for (const auto& entry : list.entries) walk(entry.conditions);
    return {out.begin(), out.end()};
}

}
