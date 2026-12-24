#pragma once

#include "PluginCatalogRules.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace b21tfa::bullion {

struct PriceRow {
    std::string plugin;
    std::uint32_t objectID{};
    std::int64_t price{};
};

// `section` is bullion, stamps, tadpole or possum; each entry is {"form": "Plugin.esm:HEX", "price": N}.
// Documents arrive in load order, a later document replaces the earlier price of the same form.
inline std::vector<PriceRow> MergePrices(const std::vector<nlohmann::json>& documents, std::string_view section)
{
    std::map<std::pair<std::string, std::uint32_t>, nlohmann::json> merged;
    const auto keyOf = [](const nlohmann::json& entry, const std::string&) -> std::optional<std::pair<std::string, std::uint32_t>> {
        const auto form = entry.find("form");
        if (form == entry.end() || !form->is_string()) return std::nullopt;
        const auto key = catalog::ParseFormKey(form->get<std::string>());
        if (!key) return std::nullopt;
        return std::make_pair(key->plugin, key->id);
    };
    for (const auto& document : documents) {
        if (catalog::ValueOr(document, "version", 0) != 1) continue;
        if (const auto found = document.find(std::string(section)); found != document.end())
            catalog::MergeSection(merged, *found, keyOf);
    }
    std::vector<PriceRow> rows;
    for (const auto& [key, entry] : merged)
        if (const auto price = entry.find("price"); price != entry.end() && price->is_number_integer())
            rows.push_back({key.first, key.second, price->get<std::int64_t>()});
    return rows;
}

}  // namespace b21tfa::bullion
