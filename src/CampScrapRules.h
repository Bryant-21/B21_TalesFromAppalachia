#pragma once

#include "PluginCatalog.h"
#include "PluginCatalogRules.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// BACUP's CampScrap/<plugin>.json: world objects FO4 can scrap through a borrowed scrap recipe.
// Pure logic: no RE:: types.
namespace b21tfa::campscrap {

inline constexpr int kVersion = 1;
inline constexpr std::string_view kFeature = "CampScrap";

struct Entry {
    catalog::FormKey object;
    catalog::FormKey recipe;
};

// "objects" merged across documents by object FormKey, later plugin wins, {"remove": true} drops the key. Rows
// without a recipe FormKey count as skipped.
inline std::vector<Entry> BuildCatalog(const std::vector<catalog::CatalogDocument>& documents, std::size_t* skipped = nullptr)
{
    using Key = std::pair<std::string, std::uint32_t>;
    std::map<Key, nlohmann::json> merged;
    const auto byObject = [](const nlohmann::json&, const std::string& mapKey) -> std::optional<Key> {
        const auto key = catalog::ParseFormKey(mapKey);
        if (!key) return std::nullopt;
        return Key{key->plugin, key->id};
    };
    for (const auto& document : documents) {
        if (catalog::ValueOr(document.json, "version", 0) != kVersion) continue;
        if (const auto found = document.json.find("objects"); found != document.json.end() && found->is_object())
            catalog::MergeSection(merged, *found, byObject);
    }
    std::size_t bad = 0;
    std::vector<Entry> entries;
    for (const auto& [object, row] : merged) {
        const auto recipe = row.is_object() ? row.find("recipe") : row.end();
        const auto key = recipe != row.end() && recipe->is_string() ? catalog::ParseFormKey(recipe->get_ref<const std::string&>())
                                                                     : std::nullopt;
        if (!key) {
            ++bad;
            continue;
        }
        entries.push_back({{object.first, object.second}, *key});
    }
    if (skipped) *skipped = bad;
    return entries;
}

}  // namespace b21tfa::campscrap
