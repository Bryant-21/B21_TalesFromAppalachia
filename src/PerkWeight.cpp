#include "pch.h"
#include "PerkWeight.h"
#include "PerkWeightRules.h"
#include "PerkCards.h"
#include "FormLookup.h"
#include "GameIDs.h"
#include <atomic>
#include <fstream>
#include <mutex>

namespace b21tfa::perkweights {
namespace {
using Stack = RE::BGSInventoryItem::Stack;
using AdjustFn = float (*)(RE::PlayerCharacter*, RE::TESBoundObject&, const Stack&, float, bool*);
AdjustFn originalAdjust{};
Catalog catalog;
std::map<std::uint32_t, RE::BGSKeyword*> keywords;
std::map<const RE::TESBoundObject*, std::set<std::uint32_t>> itemCategories;
RE::BGSKeyword* nativeGrenade{};
RE::BGSKeyword* nativeMine{};
RE::BGSKeyword* nativeWater{};
std::atomic<std::shared_ptr<const CardRanks>> activeRanks{std::make_shared<const CardRanks>()};
std::mutex refreshMutex;
bool ready{}, loaded{};

const RE::BGSKeywordForm* Keywords(RE::TESBoundObject& object, const Stack* stack)
{
    const auto* extra = stack && stack->extra ? stack->extra->GetByType<RE::ExtraInstanceData>() : nullptr;
    const auto* instance = extra && extra->base == &object && extra->data ? extra->data.get() : object.GetBaseInstanceData();
    if (instance)
        if (const auto* effective = instance->GetKeywordData()) return effective;
    if (const auto* weapon = object.As<RE::TESObjectWEAP>()) return weapon;
    if (const auto* armor = object.As<RE::TESObjectARMO>()) return armor;
    if (const auto* ammo = object.As<RE::TESAmmo>()) return ammo;
    if (const auto* aid = object.As<RE::AlchemyItem>()) return aid;
    if (const auto* misc = object.As<RE::TESObjectMISC>()) return misc;
    return nullptr;
}

std::optional<float> Evaluate(const itemrules::PerkCondition& test, RE::TESBoundObject& object, const Stack& stack)
{
    if (test.function == 864) {
        const auto* misc = object.As<RE::TESObjectMISC>();
        return misc && !misc->IsLooseMod() && misc->componentData && !misc->componentData->empty() ? 1.0F : 0.0F;
    }
    if (test.function == 432) return object.As<RE::TESObjectWEAP>() ? 1.0F : 0.0F;
    if (test.function != 560) return {};
    const auto found = keywords.find(test.parameter1);
    const auto* form = Keywords(object, &stack);
    if (found == keywords.end() || !form) return 0.0F;
    const auto& name = catalog.keywords.at(test.parameter1).editorID;
    if (form->HasKeyword(found->second) || form->HasKeywordString(name)) return 1.0F;
    if (name == "ObjectTypeDrink" && form->HasKeyword(nativeWater)) return 1.0F;
    const auto categories = itemCategories.find(&object);
    if (categories == itemCategories.end() || !categories->second.contains(test.parameter1)) return 0.0F;
    if (object.As<RE::TESObjectWEAP>())
        return name == "ObjectTypeOrdnance" && (form->HasKeyword(nativeGrenade) || form->HasKeyword(nativeMine)) ? 1.0F : 0.0F;
    return 1.0F;
}

float AdjustItemWeight(RE::PlayerCharacter* player, RE::TESBoundObject& object, const Stack& stack,
    float weight, bool* wholeStackOut)
{
    bool whole{};
    const auto original = originalAdjust(player, object, stack, weight, wholeStackOut ? &whole : nullptr);
    const auto ranks = activeRanks.load();
    auto adjusted = original;
    if (ready && player == RE::PlayerCharacter::GetSingleton() && !ranks->empty()) {
        const auto multiplier = Multiplier(catalog.entries, *ranks, [&](const auto& test) { return Evaluate(test, object, stack); });
        adjusted = wholeStackOut ? AdjustStack(original, weight, stack.count, whole, multiplier) : Adjust(original, multiplier);
    }
    if (wholeStackOut) *wholeStackOut = whole;
    return adjusted;
}

void DirtyWeight(RE::PlayerCharacter* player)
{
    if (!player || !player->inventoryList) return;
    using Fn = void (*)(RE::BGSInventoryList*);
    static REL::Relocation<Fn> dirty{ids::PerkWeights::SetCachedWeightDirty};
    dirty(player->inventoryList);
    static_cast<void>(player->GetWeightInContainer());
}
}

void Install()
{
    if (ready) return;
    try {
        const auto& document = perkcards::CatalogJson();
        if (document.is_null()) return;
        std::vector<std::string> skipped;
        auto parsed = Catalog::Read(document, &skipped);
        for (const auto& entry : skipped) spdlog::warn("perk weights: skipped {}", entry);
        if (!parsed.itemCategoriesReady) throw std::runtime_error("weight item categories require regenerated schema 1");
        // A keyword that is not loaded drops the entries that test it and the item categories that name it.
        std::map<std::uint32_t, RE::BGSKeyword*> bound;
        for (auto it = parsed.keywords.begin(); it != parsed.keywords.end();) {
            if (auto* keyword = forms::LookupForm<RE::BGSKeyword>(it->second.objectID, it->second.plugin)) {
                bound.emplace(it->first, keyword);
                ++it;
                continue;
            }
            spdlog::warn("perk weights: keyword {} not loaded; its weight entries are skipped", it->second.editorID);
            const auto id = it->first;
            std::erase_if(parsed.entries, [&](const auto& entry) {
                return std::ranges::any_of(entry.conditions, [&](const auto& test) { return test.function == 560 && test.parameter1 == id; });
            });
            for (auto& item : parsed.items) std::erase(item.keywords, id);
            it = parsed.keywords.erase(it);
        }
        auto* grenade = forms::LookupForm<RE::BGSKeyword>(0x10C415, "Fallout4.esm");
        auto* mine = forms::LookupForm<RE::BGSKeyword>(0x10C414, "Fallout4.esm");
        auto* water = forms::LookupForm<RE::BGSKeyword>(0x0F4AED, "Fallout4.esm");
        if (!grenade || !mine || !water) throw std::runtime_error("native weight category keywords not loaded");
        std::map<const RE::TESBoundObject*, std::set<std::uint32_t>> categories;
        for (const auto& item : parsed.items) {
            auto* object = forms::LookupForm<RE::TESBoundObject>(item.target.objectID, item.target.plugin);
            if (!object || (item.target.signature == "AMMO" && !object->As<RE::TESAmmo>()) ||
                (item.target.signature == "ALCH" && !object->As<RE::AlchemyItem>()) ||
                (item.target.signature == "WEAP" && !object->As<RE::TESObjectWEAP>())) {
                spdlog::warn("perk weights: item {} not loaded; skipped", item.target.editorID);
                continue;
            }
            const auto* base = Keywords(*object, nullptr);
            for (const auto keyword : item.keywords)
                if (!base || (!base->HasKeyword(bound.at(keyword)) && !base->HasKeywordString(parsed.keywords.at(keyword).editorID)))
                    categories[object].insert(keyword);
        }
        catalog = std::move(parsed);
        keywords = std::move(bound);
        itemCategories = std::move(categories);
        nativeGrenade = grenade;
        nativeMine = mine;
        nativeWater = water;
        REL::Relocation<std::uintptr_t> table{RE::VTABLE::PlayerCharacter[0]};
        originalAdjust = reinterpret_cast<AdjustFn>(table.write_vfunc(0x79, AdjustItemWeight));
        ready = true;
        spdlog::info("perk weights: installed {} source weight entries", catalog.entries.size());
    } catch (const std::exception& error) {
        spdlog::error("perk weights: source adapter unavailable: {}", error.what());
    }
}

bool SupportsCard(std::string_view card)
{
    return ready && std::ranges::any_of(catalog.entries, [&](const auto& entry) { return entry.card == card; });
}

void BeforeLoad()
{
    std::lock_guard guard(refreshMutex);
    loaded = false;
    activeRanks.store(std::make_shared<const CardRanks>());
}

void OnGameLoaded()
{
    {
        std::lock_guard guard(refreshMutex);
        loaded = true;
    }
    Refresh();
    DirtyWeight(RE::PlayerCharacter::GetSingleton());
}

void Refresh()
{
    if (!ready) return;
    auto ranks = perkcards::EffectiveCardRanks();
    std::erase_if(ranks, [](const auto& row) { return !SupportsCard(row.first); });
    std::lock_guard guard(refreshMutex);
    if (!loaded || *activeRanks.load() == ranks) return;
    activeRanks.store(std::make_shared<const CardRanks>(std::move(ranks)));
    DirtyWeight(RE::PlayerCharacter::GetSingleton());
}

float AdjustDisplayWeight(const RE::BGSInventoryItem& item, unsigned stackIndex, float weight)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto* stack = item.stackData.get();
    for (; stack && stackIndex; --stackIndex) stack = stack->nextStack.get();
    return player && item.object && stack ? player->AdjustItemWeight(*item.object, *stack, weight, nullptr) : weight;
}
}
