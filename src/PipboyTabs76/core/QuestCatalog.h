#pragma once

#include "PluginCatalog.h"
#include "PluginCatalogRules.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace b21tfa::pipboytabs::core {
struct QuestCategory {
    std::string plugin;
    std::uint32_t localID{};
    std::uint32_t category{};
};

inline std::uint32_t ClassifyFo4QuestType(std::int8_t type)
{
    if (type == 1) return 0;
    if ((type >= 2 && type <= 5) || type == 7 || (type >= 8 && type <= 14)) return 1;
    return 2;
}

// Documents of QuestCategories/<plugin>.json in load order: `settings` (categories, presentation) merge per field,
// `quests` (key form) replace or remove per plugin.
// A quest row with an unreadable form, plugin or category is dropped and counted in `skipped`.
inline std::vector<QuestCategory> ReadQuestCatalog(const std::vector<catalog::CatalogDocument>& documents,
    std::size_t* skipped = nullptr)
{
    const std::array<std::string, 5> names{"MAIN", "SIDE", "MISC", "LEADS", "EVENTS"};
    nlohmann::json settings = nlohmann::json::object();
    std::map<std::string, nlohmann::json> quests;
    for (const auto& document : documents) {
        if (document.json.value("version", 0) != 1) throw std::invalid_argument("Unsupported quest catalog");
        catalog::MergeSettings(settings, document.json.value("settings", nlohmann::json::object()));
        if (const auto section = document.json.find("quests"); section != document.json.end())
            catalog::MergeSection(quests, *section, [](const nlohmann::json& row, const std::string&) -> std::optional<std::string> {
                const auto form = row.find("form");
                if (form == row.end() || !form->is_string()) return std::nullopt;
                const auto key = catalog::ParseFormKey(form->get_ref<const std::string&>());
                if (!key) return form->get<std::string>();  // kept so the row loop counts it as skipped
                return key->plugin + ":" + std::to_string(key->id);
            });
    }
    if (settings.value("categories", nlohmann::json::array()) != names ||
        settings.value("presentation", nlohmann::json::object()).value("available", false) != true ||
        settings.at("presentation").value("component_owner", "") != "vanilla_fo4" || quests.empty())
        throw std::invalid_argument("Unsupported quest catalog");
    std::vector<QuestCategory> result;
    for (const auto& [identity, row] : quests) {
        const auto key = catalog::ParseFormKey(catalog::ValueOr(row, "form", ""));
        const auto found = std::find(names.begin(), names.end(), catalog::ValueOr(row, "category", ""));
        if (!key || key->plugin.find_first_of("/\\") != std::string::npos || found == names.end()) {
            if (skipped) ++*skipped;
            continue;
        }
        result.push_back({key->plugin, key->id, static_cast<std::uint32_t>(found - names.begin())});
    }
    return result;
}
}
