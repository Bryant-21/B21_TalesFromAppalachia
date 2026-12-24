#include "pch.h"
#include "DataAppends.h"

#include "DataAppendsRules.h"
#include "FactionRelationsCatalog.h"
#include "FormLookup.h"
#include "GameIDs.h"
#include "LegendaryLootCatalog.h"
#include "WorkshopScrapCatalog.h"

#include <algorithm>
#include <map>
#include <span>
#include <tuple>
#include <vector>

namespace b21tfa::dataappends {
namespace {
template <class T>
T* Resolve(const FormKey& key)
{
    return forms::LookupForm<T>(key.id, key.plugin);
}

RE::TESForm* ResolveForm(const FormKey& key) { return forms::LookupForm(key.id, key.plugin); }

LeveledEntry Entry(const RE::LEVELED_OBJECT& object)
{
    return {object.form ? object.form->GetFormID() : 0, object.level, object.count};
}

void AppendToFormLists(std::span<const ListAppend> rows, std::string_view label)
{
    std::size_t added{}, present{}, missing{};
    for (const auto& row : rows) {
        auto* list = Resolve<RE::BGSListForm>(row.list);
        auto* form = ResolveForm(row.form);
        if (!list || !form) {
            ++missing;
        } else if (list->ContainsItem(form)) {
            ++present;
        } else {
            // Nothing is script-added before data ready, so the end of the array is still base.
            list->arrayOfForms.push_back(form);
            ++added;
        }
    }
    spdlog::info("data appends: {} {} added, {} present, {} missing", label, added, present, missing);
}

void AppendToLeveledLists()
{
    std::size_t added{}, present{}, missing{};
    for (const auto& row : kLegendaryLoot) {
        auto* list = Resolve<RE::TESLevItem>(row.list);
        auto* form = ResolveForm(row.form);
        // The engine keeps the entry count in a byte.
        if (!list || !form || list->baseListCount == 0xFF) {
            ++missing;
            continue;
        }
        const LeveledEntry wanted{form->GetFormID(), row.level, row.count};
        const std::span entries{list->leveledLists, list->baseListCount};
        if (std::ranges::any_of(entries, [&](const RE::LEVELED_OBJECT& entry) { return Entry(entry) == wanted; })) {
            ++present;
            continue;
        }
        list->AddLeveledObject(row.level, row.count, 0, form, nullptr);
        ++added;
    }
    spdlog::info("data appends: legendary loot {} added, {} present, {} missing", added, present, missing);
}

// Saves made with the retired LegendaryLootInject quest restore its LeveledItem.AddForm copies on load. Rebuild the
// script-added set without them the way TESLeveledList::LoadGame builds it, so the next save stops carrying them.
void DropScriptAddedCopies()
{
    using RemoveAll = void (*)(RE::TESLeveledList*);
    static REL::Relocation<RemoveAll> removeAll{ids::DataAppends::RemoveAllScriptAddedLeveledObjects};
    std::map<RE::TESLevItem*, std::vector<LeveledEntry>> native;
    for (const auto& row : kLegendaryLoot) {
        auto* list = Resolve<RE::TESLevItem>(row.list);
        auto* form = ResolveForm(row.form);
        if (list && form) native[list].push_back({form->GetFormID(), row.level, row.count});
    }
    for (const auto& [list, entries] : native) {
        if (!list->scriptAddedLists) continue;
        std::vector<LeveledEntry> scripted;
        std::vector<RE::TESForm*> items;
        for (std::uint32_t i = 0; i < list->scriptListCount; ++i) {
            if (const auto* entry = list->scriptAddedLists[i]) {
                scripted.push_back(Entry(*entry));
                items.push_back(entry->form);
            }
        }
        const auto keep = ScriptAddedToKeep(scripted, entries);
        if (keep.size() == scripted.size()) continue;
        removeAll(list);
        for (const auto i : keep) list->AddScriptAddedLeveledObject(list, scripted[i].level, scripted[i].count, items[i]);
        spdlog::info("data appends: {:08X} dropped {} script-added copies of native entries", list->GetFormID(),
            scripted.size() - keep.size());
    }
}

std::int32_t FightReaction(RE::TESReactionForm& self, const RE::TESForm* other)
{
    for (auto* reaction : self.reactionList)
        if (reaction && reaction->form == other) return static_cast<std::int32_t>(reaction->fightReaction);
    return 0;  // no entry is neutral
}

// After every load: a save's faction change form replaces the whole reaction list.
void ApplyFactionRelations()
{
    using SetFightReaction = void (*)(RE::TESReactionForm*, RE::TESForm*, std::int32_t);
    using ClearCache = void (*)(RE::ProcessLists*);
    static REL::Relocation<SetFightReaction> setFightReaction{ids::DataAppends::SetFightReaction};
    static REL::Relocation<ClearCache> clearCache{ids::DataAppends::ClearCachedFactionFightReactions};
    std::size_t changed{}, missing{};
    for (const auto& pair : kFactionRelations) {
        auto* first = Resolve<RE::TESFaction>(pair.first);
        auto* second = Resolve<RE::TESFaction>(pair.second);
        if (!first || !second) {
            ++missing;
            continue;
        }
        for (const auto& [self, other, wanted] : {std::tuple{first, second, pair.firstToSecond},
                 std::tuple{second, first, pair.secondToFirst}}) {
            if (FightReaction(*self, other) == wanted) continue;
            setFightReaction(self, other, wanted);
            ++changed;
        }
    }
    if (auto* lists = RE::ProcessLists::GetSingleton(); changed && lists) clearCache(lists);
    spdlog::info("data appends: {} faction reactions set, {} of {} pairs unresolved", changed, missing,
        std::size(kFactionRelations));
}
}

void Install()
{
    AppendToFormLists({&kWorkshopMenuRoot, 1}, "workshop menu root");
    AppendToFormLists(kWorkshopScrap, "workshop scrap");
    AppendToLeveledLists();
}

void OnGameLoaded()
{
    DropScriptAddedCopies();
    ApplyFactionRelations();
}
}
