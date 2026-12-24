#include "pch.h"
#include "LeveledLists.h"
#include "PluginCatalog.h"

#include <intrin.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <random>
#include <span>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "fusionframework/Hooks.h"
#include <nlohmann/json.hpp>

#include "GameIDs.h"
#include "TalesSettings.h"
#include "LeveledListCatalog.h"
#include "LeveledListCompile.h"
#include "LeveledListConditions.h"
#include "LeveledListRoll.h"
#include "LeveledListSave.h"
#include "NukeZones.h"

namespace b21tfa::leveled {
namespace {
using AllBelowForce = RE::TESLeveledList::LeveledListAllBelowForce;
using CalculateFn = void (*)(RE::TESLeveledList*, std::uint16_t, std::uint16_t, RE::BSScrapArray<RE::CALCED_OBJECT>&,
    AllBelowForce, bool, RE::INSTANCE_FILTER*, const char*);
using ForRefFn = void (*)(RE::TESLeveledList*, RE::TESObjectREFR*, RE::BSScrapArray<RE::CALCED_OBJECT>&, bool);
using InitItemsFn = void (*)(RE::TESObjectREFR*);
using InitInventoryFn = bool (*)(RE::TESObjectREFR*, bool);
using AddLevItemFn = bool (*)(RE::TESLevItem*, RE::Actor&);
// TESObjectREFR::AddOutfitFunctor::operator()(TESForm*) -> BSContainer::ForEachResult.
using AddOutfitFn = std::uint32_t (*)(void*, RE::TESForm*);
// The meaning of the trailing scalars is unverified.
using HandleActivateFn = bool (*)(const RE::TESProduceForm*, RE::TESObjectREFR*, RE::TESObjectREFR*);
using PlaceAtMeFn = RE::TESObjectREFR* (*)(const RE::NiPoint3&, const RE::NiPoint3&, RE::TESObjectCELL*,
    RE::TESWorldSpace*, RE::TESForm&, std::uint32_t, std::uint16_t, bool, bool, bool, RE::TESObjectREFR*);

CalculateFn calculateOriginal{};
ForRefFn forRefOriginal{};
InitItemsFn initItemsOriginal{};
InitInventoryFn initInventoryOriginal{};
AddLevItemFn addLevItemOriginal{};
AddOutfitFn addOutfitOriginal{};
PlaceAtMeFn placeAtMeOriginal{};
HandleActivateFn handleActivateOriginal{};

bool trace{};
std::unordered_map<const RE::TESLeveledList*, const RE::TESForm*> owners;  // written once at install
std::atomic<std::uint64_t> rolls{}, nullSubjectRolls{};

struct CompiledList {
    const List* list{};
    bool fallback{};
    bool reachesNuke{};
};

// Written once at kGameDataReady, before the hooks; read-only afterwards.
Catalog catalog;
bool catalogLoaded{};
ConditionTable conditionTable;
std::unordered_map<const RE::TESLeveledList*, CompiledList> compiled;

RE::TESLeveledList* Component(RE::TESForm* form)
{
    if (auto* item = form ? form->As<RE::TESLevItem>() : nullptr) return item;
    if (auto* npc = form ? form->As<RE::TESLevCharacter>() : nullptr) return npc;
    return nullptr;
}

bool LoadCatalog()
{
    const auto documents = b21tfa::catalog::LoadDocuments("LeveledLists");
    const bool hasBase = std::ranges::any_of(documents, [](const auto& document) {
        return detail::Lower(document.plugin) == "seventysix.esm";
    });
    if (!hasBase)
        spdlog::error("leveled lists: no LeveledLists/SeventySix.esm.json; SeventySix lists roll through Fallout 4 "
                      "(regenerate SeventySix with the matching BACUP)");
    try {
        catalog = ParseCatalog(documents);
    } catch (const std::exception& failure) {
        spdlog::error("leveled lists: catalog rejected ({}); lists roll through Fallout 4", failure.what());
        return catalogLoaded = false;
    }
    for (const auto& warning : catalog.warnings) spdlog::warn("leveled lists: {}", warning);
    return catalogLoaded = !catalog.files.empty();
}

void CompileCatalog()
{
    conditionTable.ResolvePlacedLocations(catalog);
    std::size_t rolled{}, fallbacks{}, unloaded{}, nuclear{};
    struct FileCounts { std::size_t rolled{}, fallbacks{}, unloaded{}; };
    std::vector<FileCounts> perFile(catalog.files.size());
    std::map<std::uint16_t, std::size_t> functions;
    std::map<std::uint32_t, std::size_t> features;
    const auto loaded = [](const std::string& key, FormRole role) {
        auto* form = ResolveKey(key);
        if (!form) return false;
        switch (role) {
        case FormRole::List: return Component(form) != nullptr;
        case FormRole::Global: return form->As<RE::TESGlobal>() != nullptr;
        case FormRole::Reference: return form->As<RE::TESObjectREFR>() != nullptr;
        case FormRole::Keyword: return form->As<RE::BGSKeyword>() != nullptr;
        case FormRole::Recipe: return form->As<RE::BGSConstructibleObject>() != nullptr;
        case FormRole::Quest: return form->As<RE::TESQuest>() != nullptr;
        case FormRole::Owner: return form->As<RE::TESNPC>() || form->As<RE::TESFaction>();
        case FormRole::Entry: case FormRole::ValueGlobal: case FormRole::Any: break;
        }
        return true;
    };
    for (const auto& list : catalog.lists) {
        auto* component = Component(ResolveKey(list.target));
        if (!component) {
            ++unloaded;
            ++perFile[list.file].unloaded;
            continue;
        }
        auto fallback = FallbackOf(list, catalog, loaded);
        if (fallback.Empty()) conditionTable.Compile(list, catalog, fallback.compileError);
        const bool fallsBack = !fallback.Empty();
        const bool reachesNuke = ReachesNukeRegion(list, catalog);
        nuclear += reachesNuke;
        compiled.emplace(component, CompiledList{&list, fallsBack, reachesNuke});
        if (!fallsBack) {
            ++rolled;
            ++perFile[list.file].rolled;
            continue;
        }
        ++fallbacks;
        ++perFile[list.file].fallbacks;
        for (const auto function : fallback.functions) ++functions[function];
        for (std::uint32_t bit = 1; bit; bit <<= 1)
            if (fallback.features & bit) ++features[bit];
        spdlog::info("leveled lists: {} ({}) rolls through Fallout 4: {}", list.editorID, list.target, fallback.Describe());
    }
    spdlog::info("leveled lists: catalog of {} lists: {} FO76 rolls, {} through Fallout 4, {} targets not loaded",
        catalog.lists.size(), rolled, fallbacks, unloaded);
    for (std::size_t file = 0; file < perFile.size(); ++file)
        spdlog::info("leveled lists:   {}: {} FO76 rolls, {} through Fallout 4, {} targets not loaded", catalog.files[file],
            perFile[file].rolled, perFile[file].fallbacks, perFile[file].unloaded);
    spdlog::info("leveled lists: {} lists can roll differently inside a nuke zone", nuclear);
    for (const auto& [function, count] : functions)
        spdlog::info("leveled lists:   function {} unsupported in {} lists", function, count);
    for (const auto& [bit, count] : features)
        spdlog::info("leveled lists:   feature {:#x} unverified in {} lists", bit, count);
}

std::uint32_t FormID(const RE::TESForm* form) { return form ? form->GetFormID() : 0; }

void Trace(const RE::TESLeveledList* list, std::uint16_t level, std::uint16_t count, void* caller)
{
    const auto total = ++rolls;
    const auto subject = fusionframework::rolls::Top();
    auto* ref = subject ? subject->ref : nullptr;
    auto* cell = subject && subject->cell ? subject->cell : ref ? ref->GetParentCell() : nullptr;
    if (!ref) ++nullSubjectRolls;
    const auto owner = owners.find(list);
    const auto* location = ref ? ref->GetCurrentLocation() : nullptr;
    const auto* zone = cell ? cell->GetEncounterZone() : nullptr;
    spdlog::info(
        "leveled trace: list={:08X} level={} count={} subject={:08X} cell={:08X} zone={:08X} location={:08X} "
        "thread={} caller=+{:X} depth={} rolls={} null_subject={}",
        owner == owners.end() ? 0 : FormID(owner->second), level, count, FormID(ref), FormID(cell), FormID(zone),
        FormID(location), std::hash<std::thread::id>{}(std::this_thread::get_id()),
        reinterpret_cast<std::uintptr_t>(caller) - REX::FModule::GetExecutingModule().GetBaseAddress(),
        fusionframework::rolls::Depth(), total, nullSubjectRolls.load());
}

constexpr int kMaxDepth = 32;
thread_local int rollDepth{};
// Set while FO4 rolls an empty 0x08 template itself, so its child lists stay FO4's too.
thread_local bool rollingThroughFo4{};

std::mutex disabledMutex;
std::unordered_set<RE::TESFormID> disabled;  // refs Tales disabled for an empty 0x08 roll (TFAD)
std::atomic<std::uint64_t> generation{};      // bumped at Revert; stale queued tasks do nothing

void QueueDisabled(RE::Actor* actor, bool disable)
{
    const auto handle = actor->GetHandle();
    const auto epoch = generation.load();
    auto* tasks = F4SE::GetTaskInterface();
    if (!tasks) return;
    tasks->AddTask([handle, epoch, disable] {
        if (generation != epoch) return;
        const auto ref = handle.get();
        if (!ref) return;
        std::lock_guard lock(disabledMutex);
        if (disable && !ref->IsDisabled()) {
            ref->Disable();
            disabled.insert(ref->GetFormID());
        } else if (!disable && disabled.erase(ref->GetFormID()) && ref->IsDisabled()) {
            ref->Enable(false);
        }
    });
}

bool DisabledByUs(const RE::TESObjectREFR* ref)
{
    std::lock_guard lock(disabledMutex);
    return disabled.contains(ref->GetFormID());
}

class ThreadRandom final : public Random {
public:
    int Integer(int minimum, int maximumExclusive) override
    {
        if (maximumExclusive <= minimum + 1) return minimum;
        return std::uniform_int_distribution<int>(minimum, maximumExclusive - 1)(Engine());
    }

    float Unit() override { return std::uniform_real_distribution<float>(0.0f, 1.0f)(Engine()); }

private:
    static std::mt19937& Engine()
    {
        thread_local std::mt19937 engine{std::random_device{}()};
        return engine;
    }
};

RE::TESLeveledList* AddCalcedObject(RE::BSScrapArray<RE::CALCED_OBJECT>& out, RE::TESBoundObject* object, std::int32_t count,
    const RE::ContainerItemExtra* extra, const RE::INSTANCE_FILTER* filter, const char* name)
{
    using Fn = RE::TESLeveledList* (*)(RE::BSScrapArray<RE::CALCED_OBJECT>&, RE::TESBoundObject*, std::int32_t,
        const RE::ContainerItemExtra*, const RE::INSTANCE_FILTER*, const char*);
    static REL::Relocation<Fn> fn{ids::LeveledLists::AddCalcedObject};
    return fn(out, object, count, extra, filter, name);
}

void AddKeywordChances(const RE::TESLeveledList* list, RE::INSTANCE_FILTER& filter)
{
    using Fn = void (*)(const RE::TESLeveledList*, RE::INSTANCE_FILTER&);
    static REL::Relocation<Fn> fn{ids::LeveledLists::AddKeywordChancesToInstanceFilter};
    fn(list, filter);
}

RE::TESGlobal* SpecialGlobal(const RE::TESLeveledList* list)
{
    using Fn = RE::TESGlobal* (*)(const RE::TESLeveledList*);
    static REL::Relocation<Fn> fn{ids::LeveledLists::GetSpecialGlobal};
    return fn(list);
}

void RunEpicAdjustment(std::uint16_t playerLevel, int& level, RE::INSTANCE_FILTER& filter)
{
    using Fn = void (*)(std::uint16_t, int&, RE::INSTANCE_FILTER&);
    static REL::Relocation<Fn> fn{ids::LeveledLists::RunEpicAdjustment};
    fn(playerLevel, level, filter);
}

void CombineCalcedObjects(RE::BSScrapArray<RE::CALCED_OBJECT>& out, const RE::BSScrapArray<RE::CALCED_OBJECT>& in)
{
    using Fn = void (*)(RE::BSScrapArray<RE::CALCED_OBJECT>&, const RE::BSScrapArray<RE::CALCED_OBJECT>&);
    static REL::Relocation<Fn> fn{ids::LeveledLists::CombineCalcedObjects};
    fn(out, in);
}

// The epic roll comes before the pick and takes the roll level where
// FO4 takes the player's; the list's keyword chances and the roll level reach the filter only with
// a pick (use-all adds the chances up front). The level isn't clamped to the player's.
class EngineHost final : public RollHost {
public:
    EngineHost(const RollContext& context, RE::TESLeveledList& list, RE::INSTANCE_FILTER& filter, Random& random,
        bool useAll) :
        context_(context), list_(list), filter_(filter), random_(random), useAll_(useAll) {}

    bool HasSubject() const override { return context_.subject != nullptr; }

    bool Passes(std::span<const Condition> conditions) override
    {
        const bool passed = conditionTable.Passes(conditions, catalog, context_);
        if (trace && !conditions.empty()) {
            if (!evaluated_) evaluated_.emplace();
            evaluated_->emplace(conditions.data(), passed);
        }
        return passed;
    }

    std::optional<float> Global(const std::string& key) override
    {
        auto* global = ResolveForm<RE::TESGlobal>(key);
        return global ? std::optional<float>{global->GetValue()} : std::nullopt;
    }

    std::uint16_t ListPassed(const List&, std::uint16_t level) override
    {
        if (useAll_) AddKeywordChances(&list_, filter_);
        int adjusted = level;
        if (auto* special = SpecialGlobal(&list_);
            special && random_.Integer(0, 100) < static_cast<int>(special->GetValue())) {
            RunEpicAdjustment(level, adjusted, filter_);
            filter_.epic = true;
        }
        level_ = static_cast<std::uint16_t>(std::clamp(adjusted, 1, 0xFFFF));
        return level_;
    }

    void Picked()
    {
        if (!useAll_) AddKeywordChances(&list_, filter_);
        filter_.levelOverride = level_;
    }

    std::uint16_t Level() const { return level_; }

    // Trace: the entries whose conditions passed (entries without conditions always do).
    std::string Candidates(const List& list) const
    {
        std::string out;
        for (const auto& entry : list.entries) {
            if (!entry.conditions.empty()) {
                if (!evaluated_) continue;
                const auto found = evaluated_->find(entry.conditions.data());
                if (found == evaluated_->end() || !found->second) continue;
            }
            out += (out.empty() ? "" : ", ") + entry.form;
        }
        return out;
    }

private:
    const RollContext& context_;
    RE::TESLeveledList& list_;
    RE::INSTANCE_FILTER& filter_;
    Random& random_;
    bool useAll_;
    std::uint16_t level_{1};
    std::optional<std::unordered_map<const Condition*, bool>> evaluated_;  // trace only; a map allocates on construction
};

bool FromSeventySix(const RE::TESForm* form)
{
    constexpr std::string_view kSeventySix = "SeventySix.esm";
    const auto* file = form ? form->GetFile(0) : nullptr;
    return file && std::ranges::equal(file->GetFilename(), kSeventySix, [](char a, char b) {
        return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
    });
}

bool InScope(const List& list, const RollContext& context)
{
    auto* location = !context.cell && context.subject ? context.subject->GetCurrentLocation() : nullptr;
    return leveled::InScope(list.scope, context.cell ? std::optional{FromSeventySix(context.cell)} : std::nullopt,
        location ? std::optional{FromSeventySix(location)} : std::nullopt);
}

RollContext ContextFor(const List& list)
{
    const auto subject = fusionframework::rolls::Top();
    RollContext context;
    if (subject) {
        context.subject = subject->ref;
        context.cell = subject->cell ? subject->cell : subject->ref ? subject->ref->GetParentCell() : nullptr;
    }
    RE::TESObjectREFR* player = RE::PlayerCharacter::GetSingleton();
    context.target = RollTarget(subject ? subject->target : nullptr, list.signature == "LVLI", player);
    return context;
}

std::optional<RE::ContainerItemExtra> ItemExtra(const Entry& entry)
{
    if (!entry.extra) return std::nullopt;
    RE::ContainerItemExtra extra{ResolveKey(entry.extra->owner)};
    if (entry.extra->rank) extra.conditional.ownerRank = *entry.extra->rank;
    else if (!entry.extra->global.empty()) extra.conditional.ownerGlobal = ResolveForm<RE::TESGlobal>(entry.extra->global);
    // FO4's own constructor sets 1.0 (full); CommonLibF4's default of 100 is not the engine's.
    extra.healthMult = entry.extra->health;
    return extra;
}

// A child list rolls on the caller's filter, or on a copy under use-all.
void Emit(const Pick& pick, std::uint16_t level, RE::BSScrapArray<RE::CALCED_OBJECT>& out, AllBelowForce force,
    bool clamp, RE::INSTANCE_FILTER& filter, bool copyFilter, const char* name)
{
    const auto rollChild = [&](RE::TESLeveledList& child, const char* childName) {
        if (!copyFilter) {
            child.CalculateCurrentFormList(level, pick.quantity, out, force, clamp, &filter, childName);
            return;
        }
        auto copy = filter;
        child.CalculateCurrentFormList(level, pick.quantity, out, force, clamp, &copy, childName);
    };
    auto* form = ResolveKey(pick.form);
    if (auto* child = Component(form)) {
        rollChild(*child, name);
        return;
    }
    auto* object = form ? form->As<RE::TESBoundObject>() : nullptr;
    if (!object) return;
    const auto extra = ItemExtra(*pick.entry);
    if (auto* next = AddCalcedObject(out, object, pick.quantity, extra ? &*extra : nullptr, &filter, name))
        rollChild(*next, nullptr);
}

void RollCatalogList(RE::TESLeveledList& list, const List& entry, const RollContext& context, std::uint16_t level,
    std::uint16_t count, RE::BSScrapArray<RE::CALCED_OBJECT>& out, AllBelowForce force, bool clamp,
    RE::INSTANCE_FILTER* callerFilter, const char* name)
{
    RE::INSTANCE_FILTER local{};
    auto& filter = callerFilter ? *callerFilter : local;
    if (!name || !*name) name = list.GetOverrideName();
    const auto requestLevel = std::max<std::uint16_t>(level, 1);
    const bool eachInCount = (entry.flags & flags::kEachInCount) != 0;
    const bool useAll = !eachInCount && (entry.flags & flags::kUseAll) != 0;
    ThreadRandom random;
    RE::BSScrapArray<RE::CALCED_OBJECT> rolled;
    std::uint16_t multiplier = 1;
    const auto roll = [&](RE::INSTANCE_FILTER& rollFilter, std::uint16_t rollCount) {
        EngineHost host(context, list, rollFilter, random, useAll);
        Roller roller(catalog, host, random);
        const auto result = roller.Roll(entry, level, rollCount, static_cast<Force>(std::to_underlying(force)));
        if (!result.picks.empty()) host.Picked();
        // Child lists roll at the request level, except under use-all.
        const auto childLevel = useAll ? host.Level() : requestLevel;
        const std::size_t before = rolled.size();
        const auto kept = EmitUseAll(result.picks, result.maxCount, [&](const Pick& pick) {
            Emit(pick, childLevel, rolled, force, clamp, rollFilter, useAll, name);
            return static_cast<std::size_t>(rolled.size()) - before;
        });
        while (rolled.size() > before + kept) rolled.pop_back();
        multiplier = result.multiplier;
        if (trace) {
            std::string picks;
            for (const auto& pick : result.picks)
                picks += std::format("{}{} x{}", picks.empty() ? "" : ", ", pick.form, pick.quantity);
            spdlog::info("leveled roll: {} ({}) subject={:08X} target={:08X} level={} candidates=[{}] picks=[{}] x{} "
                         "emitted={}",
                entry.editorID, entry.target, FormID(context.subject), FormID(context.target), host.Level(),
                host.Candidates(entry), picks, result.multiplier, rolled.size() - before);
        }
    };
    if (eachInCount) {
        // Each pick is its own CalculateCurrentForm on a copy of the caller's filter.
        for (std::uint16_t i = 0; i < count; ++i) {
            auto copy = filter;
            roll(copy, 1);
        }
    } else {
        roll(filter, count);
    }
    if (multiplier > 1)
        for (auto& calced : rolled) calced.count *= multiplier;
    const auto subject = fusionframework::rolls::Top();
    auto* actor = context.subject ? context.subject->As<RE::Actor>() : nullptr;
    if (!actor || !DisablesSubjectWhenEmpty(entry, rollDepth, subject && subject->templateRoll, actor->IsPlayerRef()))
        actor = nullptr;
    if (actor && rolled.empty()) {
        // FO4's own roll gives the actor a base; it stays disabled until a roll yields something.
        rollingThroughFo4 = true;
        calculateOriginal(&list, level, count, out, force, clamp, callerFilter, name);
        rollingThroughFo4 = false;
        QueueDisabled(actor, true);
        return;
    }
    if (actor && DisabledByUs(actor)) QueueDisabled(actor, false);
    CombineCalcedObjects(out, rolled);
}

void CalculateDetour(RE::TESLeveledList* list, std::uint16_t level, std::uint16_t count,
    RE::BSScrapArray<RE::CALCED_OBJECT>& out, AllBelowForce force, bool clamp, RE::INSTANCE_FILTER* filter,
    const char* name)
{
    if (trace) Trace(list, level, count, _ReturnAddress());
    const auto found = compiled.find(list);
    if (rollingThroughFo4 || found == compiled.end() || found->second.fallback || count == 0 || rollDepth >= kMaxDepth) {
        calculateOriginal(list, level, count, out, force, clamp, filter, name);
        return;
    }
    const auto& entry = *found->second.list;
    const auto context = ContextFor(entry);
    if (!InScope(entry, context)) {
        calculateOriginal(list, level, count, out, force, clamp, filter, name);
        return;
    }
    ++rollDepth;
    const struct Unwind {
        ~Unwind() { --rollDepth; }
    } unwind;
    RollCatalogList(*list, entry, context, level, count, out, force, clamp, filter, name);
}

void ForRefDetour(RE::TESLeveledList* list, RE::TESObjectREFR* ref, RE::BSScrapArray<RE::CALCED_OBJECT>& out, bool legendary)
{
    const ScopedSubject push{{ref, nullptr, true}};
    forRefOriginal(list, ref, out, legendary);
    nukes::NoteRoll(ref);
}

void InitItemsDetour(RE::TESObjectREFR* ref)
{
    const ScopedSubject push{{ref, nullptr}};
    initItemsOriginal(ref);
}

// First access of a container's or actor's inventory rolls its container lists.
bool InitInventoryDetour(RE::TESObjectREFR* ref, bool a_arg)
{
    const ScopedSubject push{{ref, nullptr}};
    return initInventoryOriginal(ref, a_arg);
}

bool AddLevItemDetour(RE::TESLevItem* item, RE::Actor& actor)
{
    const ScopedSubject push{{&actor, nullptr}};
    return addLevItemOriginal(item, actor);
}

std::uint32_t AddOutfitDetour(void* functor, RE::TESForm* form)
{
    // AddOutfitFunctor {pRef@0, pOutfit@8, usLevel@16}.
    const ScopedSubject push{{*static_cast<RE::TESObjectREFR**>(functor), nullptr}};
    return addOutfitOriginal(functor, form);
}

// A harvest rolls with the plant as subject and the harvester as target; FO4's
// HandleActivate rolls the produce list with neither. Covers flora and trees.
bool HandleActivateDetour(const RE::TESProduceForm* produce, RE::TESObjectREFR* plant, RE::TESObjectREFR* harvester)
{
    const ScopedSubject push{{plant, nullptr, false, harvester}};
    return handleActivateOriginal(produce, plant, harvester);
}

RE::TESObjectREFR* PlaceAtMeDetour(const RE::NiPoint3& position, const RE::NiPoint3& angle, RE::TESObjectCELL* cell,
    RE::TESWorldSpace* world, RE::TESForm& base, std::uint32_t count, std::uint16_t level, bool a, bool b, bool c,
    RE::TESObjectREFR* reference)
{
    const ScopedSubject push{{reference, cell}};
    return placeAtMeOriginal(position, angle, cell, world, base, count, level, a, b, c, reference);
}

template <class Fn>
bool Hook(REL::VariantID id, Fn detour, Fn& original, const char* name)
{
    return fusionframework::hooks::Install({id, reinterpret_cast<void*>(detour), reinterpret_cast<void**>(&original)},
        std::string("leveled lists: ") + name);
}

void IndexOwners()
{
    auto* data = RE::TESDataHandler::GetSingleton();
    if (!data) return;
    for (auto* item : data->GetFormArray<RE::TESLevItem>()) owners.emplace(item, item);
    for (auto* npc : data->GetFormArray<RE::TESLevCharacter>()) owners.emplace(npc, npc);
}
}

bool Install()
{
    trace = settings::Load().GetBool("LeveledLists", "bTrace", false);
    if (trace) IndexOwners();
    if (LoadCatalog()) CompileCatalog();
    const bool hooked =
        Hook(RE::ID::TESLeveledList::CalculateCurrentFormList, &CalculateDetour, calculateOriginal, "CalculateCurrentFormList") &&
        Hook(RE::ID::TESLeveledList::CalculateCurrentFormListForRef, &ForRefDetour, forRefOriginal, "CalculateCurrentFormListForRef") &&
        Hook(ids::LeveledLists::InitLeveledItems, &InitItemsDetour, initItemsOriginal, "InitLeveledItems") &&
        Hook(ids::LeveledLists::InitInventoryIfRequired, &InitInventoryDetour, initInventoryOriginal,
            "InitInventoryIfRequired") &&
        Hook(ids::LeveledLists::AddLevItemToActor, &AddLevItemDetour, addLevItemOriginal, "AddLevItemToActor") &&
        Hook(ids::LeveledLists::AddOutfitFunctor, &AddOutfitDetour, addOutfitOriginal, "AddOutfitFunctor") &&
        Hook(ids::LeveledLists::PlaceAtMeHelper, &PlaceAtMeDetour, placeAtMeOriginal, "PlaceAtMeHelper") &&
        Hook(ids::LeveledLists::ProduceHandleActivate, &HandleActivateDetour, handleActivateOriginal,
            "TESProduceForm::HandleActivate");
    spdlog::info("leveled lists: hooks {} (trace {})", hooked ? "installed" : "incomplete", trace ? "on" : "off");
    return hooked;
}

const Catalog* LoadedCatalog() { return catalogLoaded ? &catalog : nullptr; }

bool ReachesNukeZone(RE::TESForm* list)
{
    const auto found = compiled.find(Component(list));
    return found != compiled.end() && found->second.reachesNuke;
}

bool DisabledForEmptyRoll(const RE::TESObjectREFR* ref) { return ref && DisabledByUs(ref); }

void Save(const F4SE::SerializationInterface* serial)
{
    std::vector<std::uint32_t> refs;
    {
        std::lock_guard lock(disabledMutex);
        refs.assign(disabled.begin(), disabled.end());
    }
    std::ranges::sort(refs);
    const auto words = save::EncodeDisabled(refs);
    if (!serial->OpenRecord(save::kDisabledTag, save::kVersion) ||
        !serial->WriteRecordData(words.data(), static_cast<std::uint32_t>(words.size() * sizeof(std::uint32_t))))
        spdlog::error("leveled lists: could not save {} disabled refs", refs.size());
}

bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != save::kDisabledTag) return false;
    // One spare word: a damaged length that isn't a multiple of 4 must not overrun.
    std::vector<std::uint32_t> words(length / sizeof(std::uint32_t) + 1);
    const auto read = serial->ReadRecordData(words.data(), length);
    const auto decoded = read == length && length % sizeof(std::uint32_t) == 0 && version == save::kVersion
                             ? save::DecodeDisabled(std::span{words}.first(length / sizeof(std::uint32_t)))
                             : std::nullopt;
    if (!decoded) {
        spdlog::error("leveled lists: damaged TFAD record (version {}, {} bytes); no refs restored", version, length);
        return true;
    }
    std::size_t missing{};
    std::lock_guard lock(disabledMutex);
    for (const auto id : *decoded) {
        if (const auto resolved = serial->ResolveFormID(id)) disabled.insert(*resolved);
        else ++missing;
    }
    spdlog::info("leveled lists: restored {} disabled refs ({} no longer exist)", disabled.size(), missing);
    return true;
}

void Revert()
{
    ++generation;
    std::lock_guard lock(disabledMutex);
    disabled.clear();
}

}
