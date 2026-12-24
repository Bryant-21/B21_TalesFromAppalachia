#pragma once

#include <cstdint>
#include <format>
#include <functional>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

#include "Fo76Conditions.h"
#include "LeveledListCatalog.h"
#include "LeveledListRoll.h"

namespace b21tfa::leveled {

// Every condition a roll of the list can evaluate: the list's, its entries', and those of
// the condition forms reached through 875 (each form once).
inline void ForEachCondition(const List& list, const Catalog& catalog, const std::function<void(const Condition&)>& visit)
{
    std::unordered_set<std::string> seen;
    std::function<void(const std::vector<Condition>&)> walk = [&](const std::vector<Condition>& conditions) {
        for (const auto& condition : conditions) {
            visit(condition);
            const auto& param = condition.params[0];
            if (condition.function != 875 || !param || !param->isForm) continue;
            const auto form = catalog.conditionForms.find(param->source);
            if (form != catalog.conditionForms.end() && seen.insert(param->source).second) walk(form->second);
        }
    };
    walk(list.conditions);
    for (const auto& entry : list.entries) walk(entry.conditions);
}

// A roll of the list can turn out differently inside a live nuke zone: 849 on a nuke region in the
// list, its condition forms, or any list it rolls into through an entry or a delegate.
inline bool ReachesNukeRegion(const List& list, const Catalog& catalog)
{
    std::unordered_set<const List*> seen;
    std::function<bool(const List&)> reaches = [&](const List& current) {
        if (!seen.insert(&current).second) return false;
        bool found = false;
        ForEachCondition(current, catalog, [&](const Condition& condition) {
            const auto& param = condition.params[0];
            if (found || condition.function != 849 || !param) return;
            const auto region = catalog.regions.find(param->source);
            found = region != catalog.regions.end() && region->second.nuke;
        });
        if (found) return true;
        for (const auto& entry : current.entries) {
            const auto* child = catalog.FindList(entry.form);
            if (const auto delegate = catalog.delegates.find(entry.form); !child && delegate != catalog.delegates.end())
                child = catalog.FindList(delegate->second);
            if (child && reaches(*child)) return true;
        }
        return false;
    };
    return reaches(list);
}

// What a catalog key must name. A catalog from another conversion can name a different record.
// Entry and ValueGlobal only need to exist: a pick of a record that is no bound object (a PKIN or
// OMOD, which FO4 can't hold) yields nothing, and a value's "global" that is no GLOB reads as
// its literal.
enum class FormRole { Any, List, Entry, Global, ValueGlobal, Reference, Keyword, Recipe, Quest, Owner };

inline FormRole ParamRole(std::uint16_t function)
{
    switch (function) {
    case 579: case 8007: return FormRole::Keyword;
    case 853: return FormRole::Recipe;
    case 857: return FormRole::Quest;
    default: return FormRole::Any;
    }
}

// Why a catalog list can't roll with FO76's semantics; empty means it can.
struct Fallback {
    std::vector<std::string> missingForms;
    bool unresolved{};
    std::vector<std::uint16_t> functions;
    std::uint32_t features{};
    std::string compileError;

    bool Empty() const
    {
        return missingForms.empty() && !unresolved && functions.empty() && features == 0 && compileError.empty();
    }

    std::string Describe() const
    {
        std::string out;
        const auto add = [&](const std::string& part) { out += out.empty() ? part : "; " + part; };
        if (unresolved) add("unresolved value or condition");
        for (const auto& form : missingForms) add("form " + form + " not loaded or of another type");
        for (const auto function : functions) add("function " + std::to_string(function) + " unsupported");
        if (features) add(std::format("unverified features {:#x}", features));
        if (!compileError.empty()) add(compileError);
        return out;
    }
};

using Loaded = std::function<bool(const std::string& key, FormRole role)>;

inline Fallback FallbackOf(const List& list, const Catalog& catalog, const Loaded& loaded)
{
    Fallback out;
    std::unordered_set<std::string> missing;
    const auto require = [&](const std::string& key, FormRole role) {
        if (!key.empty() && !loaded(key, role) && missing.insert(key).second) out.missingForms.push_back(key);
    };
    require(list.target, FormRole::List);
    require(list.chanceNone.global, FormRole::ValueGlobal);
    require(list.maxCount.global, FormRole::ValueGlobal);
    for (const auto& entry : list.entries) {
        require(entry.form, FormRole::Entry);
        if (const auto delegate = catalog.delegates.find(entry.form); delegate != catalog.delegates.end())
            require(delegate->second, FormRole::List);
        require(entry.level.global, FormRole::ValueGlobal);
        require(entry.count.global, FormRole::ValueGlobal);
        require(entry.chanceNone.global, FormRole::ValueGlobal);
        if (entry.extra) {
            require(entry.extra->owner, FormRole::Owner);
            require(entry.extra->global, FormRole::Global);
        }
    }
    ForEachCondition(list, catalog, [&](const Condition& condition) {
        require(condition.global, FormRole::Global);
        require(condition.reference, FormRole::Reference);
        for (const auto& param : condition.params)
            if (param && param->form) require(*param->form, ParamRole(condition.function));
    });
    out.unresolved = HasUnresolvedValues(list, catalog);
    out.functions = UnsupportedFunctions(list, catalog);
    out.features = FeaturesOf(list) & kUnverifiedFeatures;
    return out;
}

// Scope "seventysix": the subject's cell decides; without a cell, its
// current location; with neither (no subject), the roll is out of scope.
inline bool InScope(Scope scope, std::optional<bool> cellFromSeventySix, std::optional<bool> locationFromSeventySix)
{
    if (scope == Scope::Always) return true;
    if (cellFromSeventySix) return *cellFromSeventySix;
    return locationFromSeventySix.value_or(false);
}

}
