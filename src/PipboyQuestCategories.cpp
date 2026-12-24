#include "pch.h"
#include "CatalogReaderSupport.h"
#include "FormLookup.h"
#include "PipboyQuestCategories.h"
#include "PipboyTabs76/core/QuestCatalog.h"

#include <array>
#include <fstream>
#include <map>

namespace b21tfa::pipboyquests {
namespace {
std::map<std::uint32_t, std::uint32_t> categories;
}

void Load()
{
    categories.clear();
    try {
        std::size_t skipped{};
        const auto records = pipboytabs::core::ReadQuestCatalog(b21tfa::catalog::KnownDocuments("QuestCategories", 1), &skipped);
        if (skipped) spdlog::warn("quest categories: skipped {} unreadable quest rows", skipped);
        auto* data = RE::TESDataHandler::GetSingleton();
        if (!data) return;
        for (const auto& row : records) {
            if (const auto* quest = b21tfa::forms::LookupForm<RE::TESQuest>(row.localID, row.plugin))
                categories[quest->formID] = row.category;
        }
        if (categories.empty()) throw std::runtime_error("No converted catalog quests resolved");
        const auto sourceCount = categories.size();
        // The roster is display membership, including quests started externally.
        // Reading it must never call the public-event controller or start a quest.
        if (const auto* roster = b21tfa::forms::LookupForm<RE::BGSListForm>(0xFFF055, "B21_TalesFromAppalachia.esm")) {
            roster->ForEachForm([](RE::TESForm* form) {
                if (form && form->As<RE::TESQuest>()) categories[form->formID] = 4;
                return RE::BSContainer::ForEachResult::kContinue;
            });
        }
        spdlog::info("Pip-Boy quests: {} loaded forms claimed ({} source catalog forms)", categories.size(), sourceCount);
        std::map<std::string, std::array<std::size_t, 5>> perPlugin;
        for (const auto* quest : data->GetFormArray<RE::TESQuest>()) {
            const auto* file = quest ? quest->GetFile(0) : nullptr;
            if (file) ++perPlugin[std::string(file->GetFilename())][Category(quest->formID, quest->data.questType)];
        }
        for (const auto& [plugin, counts] : perPlugin)
            spdlog::info("Pip-Boy quests: {} main={} side={} misc={} leads={} events={}", plugin, counts[0], counts[1],
                         counts[2], counts[3], counts[4]);
    } catch (const std::exception& error) {
        categories.clear();
        spdlog::warn("Pip-Boy quests: vanilla fallback ({})", error.what());
    }
}

std::vector<std::pair<std::uint32_t, std::uint32_t>> Snapshot()
{
    return {categories.begin(), categories.end()};
}

std::optional<std::uint32_t> Claimed(std::uint32_t formID)
{
    const auto found = categories.find(formID);
    return found == categories.end() ? std::nullopt : std::optional(found->second);
}

std::uint32_t Category(std::uint32_t formID, std::int8_t questType)
{
    return Claimed(formID).value_or(pipboytabs::core::ClassifyFo4QuestType(questType));
}
}

extern "C" __declspec(dllexport) std::uint32_t B21_GetQuestCategoryV1(std::uint32_t formID, std::int8_t questType)
{
    return b21tfa::pipboyquests::Category(formID, questType);
}
