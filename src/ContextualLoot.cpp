#include "pch.h"
#include "ContextualLoot.h"

#include <mutex>
#include <optional>
#include <random>

#include <nlohmann/json.hpp>

#include "ContextualLootRules.h"
#include "FormLookup.h"
#include "LeveledLists.h"
#include "PluginCatalog.h"
#include "PlanKnowledge.h"

namespace b21tfa::contextual_loot {
namespace {
struct Bound {
    Catalog catalog;
    std::vector<RE::TESForm*> items;
    std::vector<RE::BGSKeyword*> keywords;
    std::vector<std::vector<const RE::TESForm*>> ammo;
    std::vector<std::pair<RE::TESBoundObject*, std::uint32_t>> tokens;
};

// Written once at kGameDataReady, read-only afterwards.
std::optional<Bound> bound;
std::mutex rollMutex;
std::mt19937 engine{std::random_device{}()};

RE::TESForm* Resolve(const FormKey& key)
{
    if (auto* form = forms::LookupForm(key.id, key.plugin)) return form;
    // An FO76 record that shares an FO4 object id converts to the FO4 record itself.
    return key.plugin == "seventysix.esm" ? forms::LookupForm(key.id, "Fallout4.esm") : nullptr;
}

struct Weapon {
    RE::BSTSmartPointer<RE::TBO_InstanceData> instance;
    const RE::BGSKeywordForm* keywords{};
    const RE::TESForm* ammo{};
};

Weapon EquippedWeapon()
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* process = player ? player->currentProcess : nullptr;
    auto* middle = process ? process->middleHigh : nullptr;
    if (!middle) return {};
    const RE::BSAutoLock lock{middle->equippedItemsLock};
    for (const auto& item : middle->equippedItems) {
        auto* weapon = item.equipIndex.index == 0 && item.item.object ? item.item.object->As<RE::TESObjectWEAP>() : nullptr;
        if (!weapon) continue;
        Weapon result{item.item.instanceData};
        const auto* data = result.instance ? static_cast<const RE::TESObjectWEAP::InstanceData*>(result.instance.get()) : &weapon->weaponData;
        result.keywords = data->keywords ? data->keywords : static_cast<const RE::BGSKeywordForm*>(weapon);
        result.ammo = data->ammo;
        return result;
    }
    return {};
}

std::uint16_t PlayerLevel()
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    return static_cast<std::uint16_t>(std::max<std::int16_t>(1, player ? player->GetLevel() : 1));
}

template <class Fn>
auto Roll(std::uint8_t prior, std::uint8_t rank, bool doubleMutation, Fn&& fn)
{
    const auto weapon = EquippedWeapon();
    Context context{.level = PlayerLevel(), .prior = prior, .rank = rank, .doubleMutation = doubleMutation};
    context.planKnown = [](std::uint32_t item) {
        auto* book = bound->items[item] ? bound->items[item]->As<RE::TESObjectBOOK>() : nullptr;
        return book && plans::PlanIsKnown(book);
    };
    context.ammo = [&weapon](std::uint32_t group) {
        // The converted weapon may lack FO76's ammo-type keyword, so its loaded ammo counts too.
        if (auto* keyword = bound->keywords[group]; keyword && weapon.keywords && weapon.keywords->HasKeyword(keyword)) return true;
        return weapon.ammo && std::ranges::find(bound->ammo[group], weapon.ammo) != bound->ammo[group].end();
    };
    context.random = [](std::uint32_t limit) { return std::uniform_int_distribution<std::uint32_t>(0, limit - 1)(engine); };
    const std::lock_guard lock{rollMutex};
    Roller roller{bound->catalog, context};
    return fn(roller);
}

void Add(RE::TESObjectREFR* container, RE::TESBoundObject* object, std::int32_t count)
{
    if (!object || count <= 0) return;
    RE::BSTSmartPointer<RE::ExtraDataList> extra;
    container->AddObjectToContainer(object, extra, count, nullptr, RE::ITEM_REMOVE_REASON::kNone);
}

void Give(RE::TESObjectREFR* container, const std::vector<Grant>& grants)
{
    const leveled::ScopedSubject subject{{container, nullptr}};
    for (const auto& grant : grants) {
        auto* form = bound->items[grant.item];
        if (auto* leveled = form ? form->As<RE::TESLevItem>() : nullptr) {
            RE::BSScrapArray<RE::CALCED_OBJECT> results;
            leveled->CalculateCurrentFormList(PlayerLevel(), static_cast<std::uint16_t>(grant.count), results);
            for (const auto& calced : results) Add(container, calced.object, calced.count);
        } else if (auto* object = form ? form->As<RE::TESBoundObject>() : nullptr) {
            Add(container, object, static_cast<std::int32_t>(grant.count));
        }
    }
}

std::uint32_t Count(RE::TESObjectREFR* container, const RE::TESBoundObject* object)
{
    auto* inventory = container->inventoryList;
    if (!inventory) return 0;
    const RE::BSAutoReadLock lock{inventory->rwLock};
    for (auto& item : inventory->data)
        if (item.object == object) return item.GetCount();
    return 0;
}

void ResolveTokens(RE::TESObjectREFR* container)
{
    for (const auto& [token, root] : bound->tokens) {
        const auto count = Count(container, token);
        if (!count) continue;
        RE::TESObjectREFR::RemoveItemData removal{token, static_cast<std::int32_t>(count)};
        container->RemoveItem(removal);
        const auto grants = Roll(0, 0, false, [&](Roller& roller) { return roller.Roll(root, count); });
        Give(container, grants);
        spdlog::debug("contextual loot: {} token(s) {:08X} in {:08X} became {} item stack(s)", count, token->GetFormID(),
            container->GetFormID(), grants.size());
    }
}

void QueueResolve(RE::TESFormID container)
{
    F4SE::GetTaskInterface()->AddTask([container] {
        if (auto* reference = RE::TESForm::GetFormByID<RE::TESObjectREFR>(container)) ResolveTokens(reference);
    });
}

// Tokens reach a corpse through its death list; a token looted before resolving resolves in the looter.
class TokenWatch final :
    public RE::BSTEventSink<RE::TESContainerChangedEvent>,
    public RE::BSTEventSink<RE::TESDeathEvent>
{
public:
    RE::BSEventNotifyControl ProcessEvent(const RE::TESContainerChangedEvent& event, RE::BSTEventSource<RE::TESContainerChangedEvent>*) override
    {
        if (event.newContainerFormID && std::ranges::any_of(bound->tokens, [&](const auto& token) {
                return token.first->GetFormID() == event.baseObjectFormID; }))
            QueueResolve(event.newContainerFormID);
        return RE::BSEventNotifyControl::kContinue;
    }

    RE::BSEventNotifyControl ProcessEvent(const RE::TESDeathEvent& event, RE::BSTEventSource<RE::TESDeathEvent>*) override
    {
        if (event.actorDying) QueueResolve(event.actorDying->GetFormID());
        return RE::BSEventNotifyControl::kContinue;
    }
};
TokenWatch watch;

// Death roots yield one token through the engine, so each parent keeps its own count, chance and flags.
bool PatchRoot(RE::TESLevItem* root, RE::TESBoundObject* token)
{
    if (!root || !token || root->baseListCount < 1 || !root->leveledLists) return false;
    root->leveledLists[0] = {token, nullptr, 1, 1, 0};
    root->baseListCount = 1;
    root->chanceNone = 0;
    root->chanceGlobal = nullptr;
    root->llFlags = static_cast<std::int8_t>(root->llFlags & ~kUseAll);
    return true;
}

std::uint32_t FixCounts(const CountFix& fix)
{
    auto* list = Resolve(fix.list);
    auto* leveled = list ? list->As<RE::TESLevItem>() : nullptr;
    auto* root = Resolve(fix.root);
    if (!leveled || !root || !leveled->leveledLists) return 0;
    std::uint32_t fixed = 0;
    for (std::int8_t i = 0; i < leveled->baseListCount; ++i) {
        auto& entry = leveled->leveledLists[i];
        if (entry.form == root && entry.level == fix.level) {
            entry.count = fix.count;
            ++fixed;
        }
    }
    return fixed;
}
}

bool Install()
{
    try {
        std::vector<nlohmann::json> documents;
        for (auto& document : catalog::LoadDocuments("ContextualLoot")) {
            const auto version = document.json.find("version");
            if (version == document.json.end() || !version->is_number_integer() || version->get<int>() != 1) {
                spdlog::warn("contextual loot: {}.json has unsupported version; skipped", document.plugin);
                continue;
            }
            documents.push_back(std::move(document.json));
        }
        if (documents.empty()) throw std::runtime_error("catalog missing");
        Bound next{Catalog::Parse(documents)};
        for (const auto& skipped : next.catalog.skipped) spdlog::warn("contextual loot: skipped {}", skipped);
        std::size_t missing = 0;
        for (const auto& item : next.catalog.items) {
            next.items.push_back(Resolve(item));
            missing += next.items.back() == nullptr;
        }
        for (const auto& group : next.catalog.ammoGroups) {
            auto* keyword = Resolve(group.keyword);
            next.keywords.push_back(keyword ? keyword->As<RE::BGSKeyword>() : nullptr);
            auto& ammo = next.ammo.emplace_back();
            for (const auto item : group.ammo)
                if (next.items[item]) ammo.push_back(next.items[item]);
        }
        bound = std::move(next);
        for (const auto& token : bound->catalog.tokens) {
            auto* form = Resolve(token.token);
            auto* object = form ? form->As<RE::TESBoundObject>() : nullptr;
            auto* root = Resolve(token.list);
            if (!PatchRoot(root ? root->As<RE::TESLevItem>() : nullptr, object)) {
                spdlog::warn("contextual loot: death root {}:{:06X} not patched; it keeps its converted fallback",
                    token.list.plugin, token.list.id);
                continue;
            }
            bound->tokens.emplace_back(object, token.root);
        }
        std::uint32_t fixed = 0;
        for (const auto& fix : bound->catalog.counts) fixed += FixCounts(fix);
        if (auto* source = RE::TESContainerChangedEvent::GetEventSource()) source->RegisterSink(&watch);
        if (auto* source = RE::TESDeathEvent::GetEventSource()) source->RegisterSink(&watch);
        spdlog::info("contextual loot: {} lists, {} items ({} unresolved), {} death roots, {} of {} global quantities restored",
            bound->catalog.lists.size(), bound->items.size(), missing, bound->tokens.size(), fixed, bound->catalog.counts.size());
        return true;
    } catch (const std::exception& error) {
        bound.reset();
        spdlog::error("contextual loot unavailable: {}", error.what());
        return false;
    }
}

DailyOpsRewards RollDailyOpsRewards(std::uint8_t prior, std::uint8_t rank, bool doubleMutation)
{
    DailyOpsRewards result;
    if (!bound) return result;
    const auto rewards = Roll(prior, rank, doubleMutation, [](Roller& roller) { return roller.RollRewards(); });
    for (const auto& grant : rewards.grants) {
        if (!bound->items[grant.item]) continue;
        result.forms.push_back(bound->items[grant.item]);
        result.counts.push_back(static_cast<std::int32_t>(grant.count));
        result.rows.push_back(grant.row);
    }
    result.xp = static_cast<std::int32_t>(rewards.xp);
    return result;
}
}
