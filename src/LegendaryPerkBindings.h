#pragma once

#include "LegendaryPerkCatalog.h"
#include "PluginCatalog.h"
#include "PluginCatalogRules.h"
#include <array>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace b21tfa::legendary {

// An unbound slot has id 0.
struct Bindings {
    std::array<std::array<catalog::FormKey, 4>, kCards.size()> perks{};
    std::array<std::array<catalog::FormKey, 4>, kCards.size()> values{};
};

// `bindings` maps B21_Legendary_<Card>_<rank> (PERK) and ..._Value (GLOB) to FormKeys; later plugins replace
// or remove ({"remove": true}) an earlier plugin's binding.
inline Bindings ReadBindings(const std::vector<catalog::CatalogDocument>& documents)
{
    std::map<std::string, nlohmann::json> merged;
    for (const auto& document : documents)
        if (const auto section = document.json.find("bindings"); section != document.json.end())
            catalog::MergeSection(merged, *section, [](const nlohmann::json&, const std::string& editorId) -> std::optional<std::string> {
                return editorId.empty() ? std::nullopt : std::optional{editorId};
            });
    const auto find = [&](const std::string& key) -> catalog::FormKey {
        // An unreadable binding (null for an unmapped FO76 form) counts as missing: only that rank is off.
        const auto item = merged.find(key);
        if (item == merged.end()) return {};
        const auto parsed = item->second.is_string() ? catalog::ParseFormKey(item->second.get_ref<const std::string&>()) : std::nullopt;
        return parsed.value_or(catalog::FormKey{});
    };
    Bindings result;
    for (std::size_t card = 0; card < kCards.size(); ++card) {
        for (std::size_t rank = 0; rank < 4; ++rank) {
            const auto key = "B21_Legendary_" + std::string(kCards[card].key) + "_" + std::to_string(rank + 1);
            result.perks[card][rank] = find(key);
            result.values[card][rank] = find(key + "_Value");
        }
    }
    return result;
}

}
