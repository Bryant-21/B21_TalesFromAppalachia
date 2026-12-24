#pragma once

#include "PluginCatalog.h"
#include "PluginCatalogRules.h"

#include <map>

namespace b21tfa::campbuild {
inline std::vector<std::pair<catalog::FormKey, catalog::FormKey>> ReadVariantGroups(
    const std::vector<catalog::CatalogDocument>& documents)
{
    using Key = std::pair<std::string, std::uint32_t>;
    std::map<Key, nlohmann::json> merged;
    for (const auto& document : documents) {
        if (!document.json.is_object() || document.json.value("version", nlohmann::json{}) != 1) continue;
        const auto section = document.json.find("recipes");
        if (section != document.json.end())
            catalog::MergeSection(merged, *section, [](const nlohmann::json&, const std::string& key) -> std::optional<Key> {
                if (const auto form = catalog::ParseFormKey(key)) return Key{form->plugin, form->id};
                return std::nullopt;
            });
    }
    std::vector<std::pair<catalog::FormKey, catalog::FormKey>> groups;
    for (const auto& [recipe, value] : merged) {
        if (!value.is_string()) continue;
        if (const auto group = catalog::ParseFormKey(value.get_ref<const std::string&>()))
            groups.emplace_back(catalog::FormKey{recipe.first, recipe.second}, *group);
    }
    return groups;
}
}
