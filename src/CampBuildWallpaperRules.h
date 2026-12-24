#pragma once

#include "CampBuildCatalogRules.h"
#include "CatalogMergeRules.h"
#include "fusionframework/ModelSwapRules.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace b21tfa::campbuild {
inline constexpr std::size_t kNoWallpaper = SIZE_MAX;

// One row of FO76's wallpaper list (BACUP CampWallpapers/<Plugin>.json). Remove (the row's "strip" field) has no model set: it
// takes the swaps off. The contract's own "remove": true deletes the row from the merged list.
struct Wallpaper {
    FormKey form, materialSwap, art;
    std::string modelSet;
    bool Remove() const { return modelSet.empty(); }
};

struct WallpaperCatalog {
    std::vector<Wallpaper> wallpapers;
    // Each FO76 MDSP's base -> wallpaper mesh pairs, keyed by its EditorID.
    std::unordered_map<std::string, ::fusionframework::modelswap::Models> modelSets;
};

// "Plugin.esm:XXXXXX", the plugin lowercased as the catalog's FormKeys are.
inline std::optional<FormKey> ParseWallpaperForm(std::string_view text)
{
    const auto key = catalog::ParseFormKey(text);
    if (!key) return std::nullopt;
    return FormKey{key->plugin, key->id};
}

// `document` is the merged view: {"wallpapers": [...], "model_swaps": {...}}.
inline WallpaperCatalog ParseMergedWallpapers(const nlohmann::json& document)
{
    WallpaperCatalog catalog;
    if (!document.is_object()) return catalog;
    const auto text = [](const nlohmann::json& row, const char* key) {
        const auto found = row.find(key);
        return found != row.end() && found->is_string() ? found->get<std::string>() : std::string{};
    };
    if (const auto sets = document.find("model_swaps"); sets != document.end() && sets->is_object())
        for (const auto& [name, pairs] : sets->items()) {
            auto& models = catalog.modelSets[name];
            for (const auto& pair : pairs.is_array() ? pairs : nlohmann::json::array()) {
                if (!pair.is_array() || pair.size() != 2 || !pair[0].is_string() || !pair[1].is_string()) continue;
                auto original = ::fusionframework::modelswap::NormalizeMeshPath(pair[0].get<std::string>());
                auto replacement = ::fusionframework::modelswap::NormalizeMeshPath(pair[1].get<std::string>());
                if (!original.empty() && !replacement.empty() && original != replacement)
                    models.try_emplace(std::move(original), std::move(replacement));
            }
        }
    const auto rows = document.find("wallpapers");
    for (const auto& row : rows != document.end() && rows->is_array() ? *rows : nlohmann::json::array()) {
        if (!row.is_object()) continue;
        const auto form = ParseWallpaperForm(text(row, "form"));
        if (!form) continue;
        Wallpaper wallpaper{*form, {}, ParseWallpaperForm(text(row, "art")).value_or(FormKey{}), {}};
        if (!catalog::ValueOr(row, "strip", false)) {
            const auto swap = ParseWallpaperForm(text(row, "material_swap"));
            const auto set = text(row, "model_swap");
            if (!swap || set.empty() || !catalog.modelSets.contains(set)) continue;
            wallpaper.materialSwap = *swap;
            wallpaper.modelSet = set;
        }
        catalog.wallpapers.push_back(std::move(wallpaper));
    }
    return catalog;
}

// Wallpapers keep first-appearance order across documents (the menu order); a later plugin replaces a row in
// place, "remove": true deletes it, new rows append. Model sets are replaced whole per EditorID.
inline WallpaperCatalog ParseWallpaperCatalog(const std::vector<catalog::CatalogDocument>& documents)
{
    std::map<std::string, nlohmann::json> sets;
    for (const auto& document : documents)
        if (const auto found = document.json.find("model_swaps"); found != document.json.end())
            catalog::MergeSection(sets, *found, [](const nlohmann::json&, const std::string& name) {
                return name.empty() ? std::nullopt : std::optional{name};
            });
    nlohmann::json merged{{"wallpapers", catalog::MergedArray(documents, "wallpapers", {"form"})}, {"model_swaps", nlohmann::json::object()}};
    for (auto& [name, pairs] : sets) merged["model_swaps"][name] = std::move(pairs);
    return ParseMergedWallpapers(merged);
}

// The mesh a wallpaper swaps this wall model for, or null when it has none for it.
inline const std::string* WallpaperMesh(const WallpaperCatalog& catalog, const Wallpaper& wallpaper, std::string_view model)
{
    const auto set = catalog.modelSets.find(wallpaper.modelSet);
    if (wallpaper.Remove() || set == catalog.modelSets.end() || model.empty()) return nullptr;
    const auto found = set->second.find(::fusionframework::modelswap::NormalizeMeshPath(model));
    return found != set->second.end() ? &found->second : nullptr;
}

inline bool TakesWallpaper(const WallpaperCatalog& catalog, std::string_view model)
{
    return std::ranges::any_of(catalog.wallpapers, [&](const Wallpaper& wallpaper) { return WallpaperMesh(catalog, wallpaper, model); });
}

// The wall's own wallpaper can't be applied again, and Remove needs a wallpaper to take off.
inline bool WallpaperApplies(const WallpaperCatalog& catalog, std::size_t index, std::size_t current)
{
    if (index >= catalog.wallpapers.size()) return false;
    return catalog.wallpapers[index].Remove() ? current != kNoWallpaper : index != current;
}

// The list opens on the wall's wallpaper, or on the first wallpaper when it has none.
inline std::size_t InitialWallpaper(const WallpaperCatalog& catalog, std::size_t current)
{
    if (current < catalog.wallpapers.size()) return current;
    const auto first = std::ranges::find_if(catalog.wallpapers, [](const Wallpaper& wallpaper) { return !wallpaper.Remove(); });
    return first != catalog.wallpapers.end() ? static_cast<std::size_t>(first - catalog.wallpapers.begin()) : 0;
}

// Build leaves out FO76's wallpaper category (Modify > Wallpapers and its interior folder): its recipes make OMODs.
inline bool WallpaperFolder(const FormKey& keyword)
{
    return keyword.plugin == "seventysix.esm" && (keyword.object == 0x840CA5 || keyword.object == 0x846305);
}
}
