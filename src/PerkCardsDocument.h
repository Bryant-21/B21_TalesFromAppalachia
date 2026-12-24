#pragma once

#include "PluginCatalogRules.h"

#include <nlohmann/json.hpp>

#include <cstdio>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// PerkCards/<Plugin>.json documents merged back into the
// catalog object the perk-card readers were written against: `HEX:Plugin` keys, `{plugin, object_id,
// signature}` bindings, `cards[].key`.
namespace b21tfa::perkcards::document {

inline bool IsPluginFile(std::string_view plugin)
{
    const auto dot = plugin.rfind('.');
    if (dot == std::string_view::npos) return false;
    const auto extension = catalog::LowerAscii(plugin.substr(dot));
    return extension == ".esm" || extension == ".esp" || extension == ".esl";
}

// "Plugin.esm:3D295E" -> "3D295E:Plugin.esm" (plugin case as written; 6 digits, 8 above 0xFFFFFF).
inline std::optional<std::string> LegacyKey(std::string_view text)
{
    const auto key = catalog::ParseFormKey(text);
    if (!key) return std::nullopt;
    const auto plugin = text.substr(0, text.find(':'));
    if (!IsPluginFile(plugin)) return std::nullopt;
    char hex[9]{};
    std::snprintf(hex, sizeof hex, key->id <= 0xFFFFFFu ? "%06X" : "%08X", key->id);
    return std::string(hex) + ':' + std::string(plugin);
}

inline nlohmann::json ToLegacy(const nlohmann::json& value)
{
    if (value.is_string()) {
        const auto key = LegacyKey(value.get_ref<const std::string&>());
        return key ? nlohmann::json(*key) : value;
    }
    if (value.is_array()) {
        auto out = nlohmann::json::array();
        for (const auto& item : value) out.push_back(ToLegacy(item));
        return out;
    }
    if (!value.is_object()) return value;

    const auto form = value.find("form");
    const auto binding = form != value.end() && form->is_string() ? catalog::ParseFormKey(form->get<std::string>()) : std::nullopt;
    const auto legacy = binding ? LegacyKey(form->get<std::string>()) : std::nullopt;
    auto out = nlohmann::json::object();
    if (legacy) {
        const auto separator = legacy->find(':');
        out["plugin"] = legacy->substr(separator + 1);
        char hex[7]{};
        std::snprintf(hex, sizeof hex, "%06X", binding->id & 0xFFFFFFu);
        out["object_id"] = hex;
    }
    for (const auto& [name, item] : value.items()) {
        if (legacy && name == "form") continue;
        const auto key = LegacyKey(name);
        out[key ? *key : name] = ToLegacy(item);
    }
    return out;
}

namespace detail {
inline std::optional<std::string> CanonicalOf(const nlohmann::json& text)
{
    if (!text.is_string()) return std::nullopt;
    const auto key = catalog::ParseFormKey(text.get<std::string>());
    if (!key) return std::nullopt;
    return key->plugin + ':' + std::to_string(key->id);
}

// Applies one array section keyed by `field` and stores the winners, ordered by key, in `out[section]`.
inline void MergeKeyed(const std::vector<nlohmann::json>& documents, const char* section, const char* field, nlohmann::json& out)
{
    std::map<std::string, nlohmann::json> rows;
    for (const auto& document : documents) {
        const auto found = document.find(section);
        if (found == document.end()) continue;
        catalog::MergeSection(rows, *found, [&](const nlohmann::json& entry, const std::string&) -> std::optional<std::string> {
            const auto key = entry.find(field);
            return key == entry.end() ? std::nullopt : CanonicalOf(*key);
        });
    }
    auto array = nlohmann::json::array();
    for (auto& [key, row] : rows) array.push_back(std::move(row));
    out[section] = std::move(array);
}

inline void MergeMap(const std::vector<nlohmann::json>& documents, const char* section, nlohmann::json& out)
{
    std::map<std::string, nlohmann::json> rows;
    std::map<std::string, std::string> spelling;
    for (const auto& document : documents) {
        const auto found = document.find(section);
        if (found == document.end() || !found->is_object()) continue;
        for (const auto& [name, entry] : found->items()) {
            const auto key = CanonicalOf(name);
            if (!key) continue;
            catalog::MergeSection(rows, nlohmann::json::object({{name, entry}}),
                [&](const nlohmann::json&, const std::string&) { return std::optional<std::string>(*key); });
            spelling[*key] = name;
        }
    }
    auto object = nlohmann::json::object();
    for (auto& [key, row] : rows) object[spelling[key]] = std::move(row);
    out[section] = std::move(object);
}
}  // namespace detail

// Documents in load order; returns the legacy-shaped catalog, or null when none has version 1.
// `settings` merge per field; cards/excluded (by `form`), weight_items (by `source_item`),
// effect_records and target_forms (by map key) replace whole entries, `"remove": true` deletes them.
inline nlohmann::json MergeDocuments(const std::vector<nlohmann::json>& documents)
{
    std::vector<nlohmann::json> accepted;
    for (const auto& document : documents)
        if (document.is_object() && document.value("version", 0) == 1) accepted.push_back(document);
    if (accepted.empty()) return nullptr;

    nlohmann::json settings = nlohmann::json::object();
    for (const auto& document : accepted)
        if (const auto found = document.find("settings"); found != document.end()) catalog::MergeSettings(settings, *found);

    nlohmann::json merged = nlohmann::json::object();
    merged["schema_version"] = 1;
    for (const auto& [name, value] : settings.items()) merged[name] = value;
    detail::MergeKeyed(accepted, "cards", "form", merged);
    detail::MergeKeyed(accepted, "excluded", "form", merged);
    detail::MergeKeyed(accepted, "weight_items", "source_item", merged);
    detail::MergeMap(accepted, "effect_records", merged);
    detail::MergeMap(accepted, "target_forms", merged);
    for (const char* section : {"cards", "excluded"})
        for (auto& entry : merged[section])
            if (const auto form = entry.find("form"); form != entry.end()) {
                entry["key"] = *form;
                entry.erase("form");
            }
    return ToLegacy(merged);
}

}  // namespace b21tfa::perkcards::document
