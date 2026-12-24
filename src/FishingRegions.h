#pragma once

#include "FishingCatalog.h"
#include <algorithm>

namespace b21tfa::fishing {

// Catch lists by region: each region entry of the master list tests LocationHasKeyword (8007) on one keyword.
inline std::vector<std::uint32_t> RegionKeywords(const Catalog& catalog)
{
    const auto* master = catalog.Find(catalog.DefaultObject("FishingMasterLL_DO"));
    if (!master) throw std::runtime_error("Missing fishing master list");
    std::vector<std::uint32_t> result;
    for (const auto& entry : catalog.List(*master).entries)
        for (const auto& condition : entry.conditions)
            if (condition.function == 8007) result.push_back(condition.parameter1);
    return result;
}

struct RegionRow {
    std::string place;
    std::uint32_t region{};
};

// FishingRegions/<plugin>.json: {"regions": [{"place": "Plugin.esm:ID", "region": "<region keyword EditorID>"}]}: a
// worldspace or location outside Appalachia whose casts run that FO76 region's catch lists. Rows come back in load
// order, so a later plugin's row for the same place wins; a row naming no master-list region goes to `skipped`.
inline std::vector<RegionRow> ReadRegionLedger(const Catalog& catalog, const std::vector<nlohmann::json>& documents,
                                               std::vector<std::string>& skipped)
{
    const auto regions = RegionKeywords(catalog);
    std::vector<RegionRow> result;
    for (const auto& document : documents) {
        const auto rows = document.find("regions");
        if (rows == document.end() || !rows->is_array()) continue;
        for (const auto& row : *rows) {
            const auto text = [&](const char* key) {
                const auto found = row.is_object() ? row.find(key) : row.end();
                return found != row.end() && found->is_string() ? found->get<std::string>() : std::string{};
            };
            const auto place = text("place");
            const auto* keyword = catalog.Find(std::string_view(text("region")));
            if (place.empty() || !keyword || std::ranges::find(regions, keyword->sourceID) == regions.end())
                skipped.push_back(row.dump());
            else
                result.push_back({place, keyword->sourceID});
        }
    }
    return result;
}

}
