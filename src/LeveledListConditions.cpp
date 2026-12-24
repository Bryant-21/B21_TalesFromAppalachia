#include "pch.h"
#include "Pets.h"
#include "LeveledListConditions.h"

#include <algorithm>
#include <format>
#include <optional>

#include "Challenges.h"
#include "DailyOps.h"
#include "EncounterSpawns.h"
#include "Fishing.h"
#include "FormLookup.h"
#include "Fo76Conditions.h"
#include "LeveledListCompile.h"
#include "NukeZones.h"
#include "PlanKnowledge.h"
#include "PlayerGhoul.h"

namespace b21tfa::leveled {
namespace {
// FO4 condition parameter types that carry a number rather than a form pointer.
bool NumericParam(RE::SCRIPT_PARAM_TYPE type)
{
    using enum RE::SCRIPT_PARAM_TYPE;
    switch (type) {
    case kChar: case kInt: case kFloat: case kAxis: case kAnimGroup: case kSex: case kScriptVar: case kStage:
    case kCrimeType: case kFormType: case kMiscStat: case kVATSValue: case kVATSValueData: case kEventFunction:
    case kEventFunctionMember: case kEventFunctionData: case kAlignment: case kCritStage: case kAlias:
    case kRelationshipRank: case kCastingSource: case kWardState: case kPackageDataNumeric:
        return true;
    default:
        return false;
    }
}

std::optional<std::string> Build(const Condition& condition, const FunctionRule& rule, RE::TESConditionItem& item, bool& needsRef)
{
    const auto functions = RE::SCRIPT_FUNCTION::GetScriptFunctions();
    if (rule.fo4Function >= functions.size()) return std::format("FO4 function {} is out of range", rule.fo4Function);
    const auto& function = functions[rule.fo4Function];
    needsRef = function.referenceFunction;
    item.next = nullptr;
    item.data.condition = static_cast<std::uint8_t>(condition.op);
    item.data.compareOr = 0;  // Fo76Conditions.h groups OR runs; items are evaluated one at a time
    item.data.swapsSubjectAndTarget = condition.swap;
    if (!condition.global.empty()) {
        item.data.global = ResolveForm<RE::TESGlobal>(condition.global);
        if (!item.data.global) return "comparison global " + condition.global + " not loaded";
        item.data.valueIsGlobal = 1;
    } else {
        item.data.value = condition.value;
    }
    item.data.functionData.function = static_cast<RE::SCRIPT_OUTPUT>(rule.fo4Function);
    for (std::size_t i = 0; i < 2; ++i) {
        const auto& param = condition.params[i];
        void* value{};
        bool isForm{};
        if (i == 0 && rule.fo4Param1) {
            value = RE::TESForm::GetFormByID(*rule.fo4Param1);
            isForm = true;
            if (!value) return std::format("Fallout4.esm form {:06X} not loaded", *rule.fo4Param1);
        } else if (param && param->isForm) {
            if (!param->form) return "parameter " + param->source + " has no converted form";
            value = ResolveKey(*param->form);
            isForm = true;
            if (!value) return "parameter " + *param->form + " not loaded";
        } else if (param) {
            value = reinterpret_cast<void*>(static_cast<std::uintptr_t>(param->raw));
        }
        if (i >= function.paramCount) {
            if (value) return std::format("FO4 function {} takes {} parameters", rule.fo4Function, function.paramCount);
            continue;
        }
        const auto& expected = function.parameters[i];
        const bool number = NumericParam(expected.paramType.get());
        if (value && isForm == number)
            return std::format("parameter {} of FO4 function {} has the wrong type", i + 1, rule.fo4Function);
        if (!value && !number && !expected.optional)
            return std::format("parameter {} of FO4 function {} is missing", i + 1, rule.fo4Function);
        item.data.functionData.param[i] = value;
    }
    switch (condition.runOn) {
    case RunOn::Subject:
    case RunOn::InstanceOwner:  // Test binds the owner as the subject
    case RunOn::Players:        // never evaluated: RunOnShortCircuit answers it
        item.data.object = RE::CONDITIONITEMOBJECT::kSelf;
        return std::nullopt;
    case RunOn::Target:
        item.data.object = RE::CONDITIONITEMOBJECT::kTarget;
        return std::nullopt;
    case RunOn::Reference: {
        auto* ref = ResolveForm<RE::TESObjectREFR>(condition.reference);
        if (!ref) return "run-on reference " + condition.reference + " not loaded";
        item.data.object = RE::CONDITIONITEMOBJECT::kRef;
        item.data.runOnRef = ref->GetHandle();
        return std::nullopt;
    }
    default:
        return std::string("unsupported run-on");
    }
}

RE::TESObjectREFR* RunOnRef(const Condition& condition, const RollContext& context)
{
    auto* subject = condition.swap ? context.target : context.subject;
    auto* target = condition.swap ? context.subject : context.target;
    switch (condition.runOn) {
    case RunOn::Subject: case RunOn::InstanceOwner: return subject;
    case RunOn::Target: return target;
    case RunOn::Reference: return ResolveForm<RE::TESObjectREFR>(condition.reference);
    default: return nullptr;
    }
}

std::optional<float> Comparison(const Condition& condition)
{
    if (condition.global.empty()) return condition.value;
    auto* global = ResolveForm<RE::TESGlobal>(condition.global);
    return global ? std::optional<float>{global->GetValue()} : std::nullopt;
}

float Bit(bool value) { return value ? 1.0f : 0.0f; }

std::optional<float> FloatSetting(const char* name)
{
    auto* settings = RE::GameSettingCollection::GetSingleton();
    const auto* setting = settings ? settings->GetSetting(name) : nullptr;
    if (!setting || setting->GetType() != RE::Setting::SETTING_TYPE::kFloat) return std::nullopt;
    return setting->GetFloat();
}

// 765 runs from fTimeSpanAfternoonEnd to fTimeSpanSunriseStart,
// wrapping past midnight when the end is not after the start.
std::optional<float> AnyNight()
{
    auto* calendar = RE::Calendar::GetSingleton();
    const auto start = FloatSetting("fTimeSpanAfternoonEnd");
    const auto end = FloatSetting("fTimeSpanSunriseStart");
    if (!calendar || !calendar->gameHour || !start || !end) return std::nullopt;
    const auto hour = calendar->gameHour->GetValue();
    if (*end <= *start) return Bit(hour >= *start || hour < *end);
    return Bit(hour >= *start && hour < *end);
}

bool InRegion(RE::TESObjectREFR* ref, const Region& region)
{
    auto* cell = ref ? ref->GetParentCell() : nullptr;
    auto* world = cell ? cell->worldSpace : nullptr;
    if (!world || world != ResolveKey(region.world)) return false;
    const auto position = ref->GetPosition();
    return std::ranges::any_of(region.polygons,
        [&](const Polygon& polygon) { return PointInPolygon(polygon, position.x, position.y); });
}

bool InNukeZone(RE::TESObjectREFR* ref, RE::TESObjectCELL* cell, RE::TESFormID region)
{
    if (!cell && ref) cell = ref->GetParentCell();
    auto* world = cell ? cell->worldSpace : nullptr;
    return ref && world && nukes::InNukeRegion(region, world->GetFormID(), ref->GetPositionX(), ref->GetPositionY());
}

// CommonLib's GetEditorLocation() compiles to slot 0x4D, the NiPoint3 out-parameter overload (MSVC
// reverses overload order). The parameterless one is slot 0x4C on OG 1.10.163 and AE.
RE::BGSLocation* EditorLocationOf(RE::TESObjectREFR* ref)
{
    using GetEditorLocation = RE::BGSLocation* (*)(RE::TESObjectREFR*);
    const auto vtable = *reinterpret_cast<const std::uintptr_t* const*>(ref);
    return reinterpret_cast<GetEditorLocation>(vtable[0x4C])(ref);
}

float QuestCompleted(RE::TESQuest* quest)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    RE::TESConditionItem condition{};
    condition.data.value = 1.0f;
    condition.data.object = RE::CONDITIONITEMOBJECT::kSelf;
    condition.data.functionData.function = static_cast<RE::SCRIPT_OUTPUT>(543);  // GetQuestCompleted
    condition.data.functionData.param[0] = quest;
    return Bit(player && condition.IsTrue(player, player));
}
}

RE::TESForm* ResolveKey(const std::string& key)
{
    // The load order is fixed once data is ready, so a key's runtime FormID never changes; only hits are kept.
    thread_local std::unordered_map<std::string, RE::TESFormID> resolved;
    if (const auto hit = resolved.find(key); hit != resolved.end()) return RE::TESForm::GetFormByID(hit->second);
    const auto split = SplitKey(key);
    const auto id = split ? forms::LookupFormID(split->second, split->first) : 0;
    if (!id) return nullptr;
    resolved.emplace(key, id);
    return RE::TESForm::GetFormByID(id);
}

bool ConditionTable::Compile(const List& list, const Catalog& catalog, std::string& reason)
{
    std::optional<std::string> failure;
    ForEachCondition(list, catalog, [&](const Condition& condition) {
        if (const auto& param = condition.params[0]; condition.function == 849 && param && param->form) {
            const auto region = catalog.regions.find(param->source);
            const auto split = SplitKey(*param->form);
            if (region != catalog.regions.end() && region->second.nuke && split)
                if (const auto id = forms::LookupFormID(split->second, split->first)) nukeRegions_.try_emplace(*param->form, id);
        }
        if (failure || native_.contains(&condition)) return;
        const auto rule = RuleFor(condition);
        if (rule.kind != Kind::Native) return;
        NativeItem native;
        if (auto error = Build(condition, rule, native.item, native.needsRef)) {
            failure = std::format("function {}: {}", condition.function, *error);
            return;
        }
        native_.emplace(&condition, native);
    });
    if (failure) reason = *failure;
    return !failure;
}

void ConditionTable::ResolvePlacedLocations(const Catalog& catalog)
{
    for (const auto& [ref, location] : catalog.ess.placedLocations) {
        // Temporary references exist only while their cell is loaded, so key by FormID, not by form.
        const auto split = SplitKey(ref);
        const auto id = split ? forms::LookupFormID(split->second, split->first) : 0;
        auto* resolved = ResolveForm<RE::BGSLocation>(location);
        if (id && resolved) placedLocations_.emplace(id, resolved);
    }
    spdlog::info("leveled lists: {} of {} placed-actor locations resolved", placedLocations_.size(),
        catalog.ess.placedLocations.size());
}

RE::BGSLocation* ConditionTable::EditorLocation(RE::TESObjectREFR* ref, RE::TESObjectCELL* cell) const
{
    if (ref)
        if (const auto placed = placedLocations_.find(ref->GetFormID()); placed != placedLocations_.end())
            return placed->second;
    if (!cell && ref) cell = ref->GetParentCell();
    if (cell)
        if (auto* zone = cell->GetEncounterZone(); zone && zone->data.location) return zone->data.location;
    // Interior: the cell's location; exterior: the location claiming the editor coordinate.
    if (ref)
        if (auto* location = EditorLocationOf(ref)) return location;
    return cell ? cell->GetLocation() : nullptr;
}

bool ConditionTable::Passes(std::span<const Condition> conditions, const Catalog& catalog, const RollContext& context) const
{
    if (conditions.empty()) return true;
    // Traded places: the ref's own cell is found from the ref, so the subject's known cell is dropped.
    const RollContext traded{context.target, nullptr, context.subject};
    ConditionEvaluator evaluator(catalog, [&](const Condition& condition, bool swapped) {
        return Test(condition, catalog, swapped ? traded : context);
    });
    return evaluator.Evaluate(conditions);
}

std::optional<bool> ConditionTable::Test(const Condition& condition, const Catalog& catalog, const RollContext& rolled) const
{
    if (const auto fixed = RunOnShortCircuit(condition.runOn, rolled.subject != nullptr)) return *fixed;
    // Tales has no instancing, so the player owns every instance.
    const RollContext owner{RE::PlayerCharacter::GetSingleton(), nullptr, rolled.target};
    const auto& context = condition.runOn == RunOn::InstanceOwner ? owner : rolled;
    const auto rule = RuleFor(condition);
    auto* ref = RunOnRef(condition, context);
    std::optional<float> left;
    switch (rule.kind) {
    case Kind::Native: {
        const auto found = native_.find(&condition);
        if (found == native_.end()) return std::nullopt;
        if (found->second.needsRef && !ref) return false;
        RE::ConditionCheckParams params{};
        params.actionRef = context.subject;
        params.targetRef = context.target;
        return const_cast<RE::TESConditionItem&>(found->second.item).IsTrue(params);
    }
    case Kind::Fixed:
        left = rule.fixed;
        break;
    case Kind::Provider:
        left = Provider(condition, catalog, context, ref);
        break;
    default:
        return std::nullopt;
    }
    const auto right = Comparison(condition);
    if (!left || !right) return std::nullopt;
    return Compare(condition.op, *left, *right);
}

std::optional<float> ConditionTable::Provider(const Condition& condition, const Catalog& catalog,
    const RollContext& context, RE::TESObjectREFR* ref) const
{
    const auto& param = condition.params[0];
    switch (condition.function) {
    case 579:
    case 8007: {
        auto* keyword = ResolveForm<RE::BGSKeyword>(*param->form);
        if (!keyword) return std::nullopt;
        auto* location = EditorLocation(ref, ref == context.subject ? context.cell : nullptr);
        for (; location; location = condition.function == 8007 ? location->parentLoc : nullptr)
            if (location->HasKeyword(keyword) || encounters::LocationHasRolledKeyword(location, keyword)) return 1.0f;
        return 0.0f;
    }
    case 737: {
        // FO4 has one sky, so the weather at any loaded ref is the current one (as 865).
        auto* sky = RE::Sky::GetSingleton();
        const auto found = fishing::WeatherHasKeyword(sky ? sky->currentWeather : nullptr, SplitKey(param->source)->second);
        return found ? std::optional<float>{Bit(*found)} : std::nullopt;
    }
    case 149: {
        // FO4 has one sky, so a region's weather is the current one while the player stands in it (inferred).
        auto* sky = RE::Sky::GetSingleton();
        auto* current = sky ? sky->currentWeather : nullptr;
        auto* wanted = ResolveKey(*param->form);
        if (!current || !wanted) return 0.0f;
        auto* list = wanted->As<RE::BGSListForm>();
        const bool weather = list ? list->ContainsItem(current) : wanted == current;
        return Bit(weather && InRegion(RE::PlayerCharacter::GetSingleton(), catalog.regions.at(condition.params[1]->source)));
    }
    case 765:
        return AnyNight();
    case 846:
        // SQ_VerdantSeasonAV: nothing sets it here.
        return 0.0f;
    case 849: {
        const auto& region = catalog.regions.at(param->source);
        if (!region.nuke) return Bit(InRegion(ref, region));
        const auto id = nukeRegions_.find(*param->form);
        return Bit(id != nukeRegions_.end() && InNukeZone(ref, ref == context.subject ? context.cell : nullptr, id->second));
    }
    case 853: {
        auto* recipe = ResolveForm<RE::BGSConstructibleObject>(*param->form);
        return recipe ? std::optional<float>{Bit(plans::RecipeIsKnown(*recipe))} : std::nullopt;
    }
    case 857: {
        auto* quest = ResolveForm<RE::TESQuest>(*param->form);
        return quest ? std::optional<float>{QuestCompleted(quest)} : std::nullopt;
    }
    case 906: {
        const auto completed = challenges::IsCompleted(SplitKey(param->source)->second);
        return completed ? std::optional<float>{Bit(*completed)} : std::nullopt;
    }
    case 938: {
        // "Does the subject player currently have the given challenge?" The subject is the safe being
        // filled, so this answers for the looting player, as 906 does.
        const auto active = challenges::IsActive(*ChallengeParam(*param));
        return active ? std::optional<float>{Bit(*active)} : std::nullopt;
    }
    case 940: return Bit(pets::HasActivePet());
    case 941: return static_cast<float>(pets::ActiveLevel());
    case 5002:
        return Bit(dailyops::OperationActive());
    case 10017:
        return Bit(ref && ref == RE::PlayerCharacter::GetSingleton() && ghoul::IsGhoul());
    default:
        return std::nullopt;
    }
}

}
