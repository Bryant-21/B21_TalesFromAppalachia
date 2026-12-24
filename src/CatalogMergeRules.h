#pragma once

#include "PluginCatalog.h"
#include "PluginCatalogRules.h"

#include <initializer_list>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Pure helpers shared by the migrated catalog readers: keyed merge of a section across documents.
namespace b21tfa::catalog {

// Array-section key helper: the entry's FormKey field (or first element of a FormKey list), normalised to lowercase plugin + id.
inline std::optional<std::string> FormKeyField(const nlohmann::json& entry, const char* field)
{
    const auto found = entry.is_object() ? entry.find(field) : entry.end();
    if (found == entry.end()) return std::nullopt;
    const nlohmann::json* text = &*found;
    if (text->is_array() && !text->empty()) text = &text->front();  // list-valued key fields contribute their first FormKey
    if (!text->is_string()) return std::nullopt;
    const auto key = ParseFormKey(text->get_ref<const std::string&>());
    if (!key) return std::nullopt;
    return key->plugin + ":" + std::to_string(key->id);
}

// Joined normalised FormKeys of `fields` ("" for a field that is absent or null); nullopt when none is present.
inline std::optional<std::string> JoinedFormKeys(const nlohmann::json& entry, std::initializer_list<const char*> fields)
{
    std::string joined;
    bool any = false, first = true;
    for (const char* field : fields) {
        const auto key = FormKeyField(entry, field);
        any |= key.has_value();
        if (!first) joined += '|';
        first = false;
        joined += key.value_or(std::string{});
    }
    return any ? std::optional{joined} : std::nullopt;
}

// Later-wins merge of one section across documents, keyed by the joined FormKey fields.
inline std::map<std::string, nlohmann::json> MergeKeyed(const std::vector<CatalogDocument>& documents, const char* section,
                                                        std::initializer_list<const char*> keyFields)
{
    std::map<std::string, nlohmann::json> merged;
    for (const auto& document : documents)
        if (const auto found = document.json.find(section); found != document.json.end())
            MergeSection(merged, *found, [&](const nlohmann::json& entry, const std::string&) { return JoinedFormKeys(entry, keyFields); });
    return merged;
}

// The merged section as a JSON array in first-appearance order: a later plugin's entry replaces the
// earlier one in place, "remove": true erases it, new keys append (load order). keyOf(entry) -> optional<string>.
template <class KeyOf>
nlohmann::json MergedArrayBy(const std::vector<CatalogDocument>& documents, const char* section, KeyOf&& keyOf)
{
    std::map<std::string, std::size_t> slot;
    std::vector<nlohmann::json> rows;
    std::vector<bool> live;
    const auto apply = [&](const nlohmann::json& entry) {
        if (!entry.is_object()) return;
        const auto key = keyOf(entry);
        if (!key) return;
        const auto removeFlag = entry.find("remove");
        const bool remove = removeFlag != entry.end() && removeFlag->is_boolean() && removeFlag->get<bool>();
        const auto found = slot.find(*key);
        if (remove) {
            if (found != slot.end()) {
                live[found->second] = false;
                slot.erase(found);
            }
        } else if (found != slot.end()) {
            rows[found->second] = entry;
        } else {
            slot.emplace(*key, rows.size());
            rows.push_back(entry);
            live.push_back(true);
        }
    };
    for (const auto& document : documents) {
        const auto found = document.json.find(section);
        if (found == document.json.end()) continue;
        if (found->is_array()) {
            for (const auto& entry : *found) apply(entry);
        } else if (found->is_object()) {
            for (const auto& item : found->items()) apply(item.value());
        }
    }
    auto out = nlohmann::json::array();
    for (std::size_t i = 0; i < rows.size(); ++i)
        if (live[i]) out.push_back(std::move(rows[i]));
    return out;
}

inline nlohmann::json MergedArray(const std::vector<CatalogDocument>& documents, const char* section,
                                  std::initializer_list<const char*> keyFields)
{
    return MergedArrayBy(documents, section, [&](const nlohmann::json& entry) { return JoinedFormKeys(entry, keyFields); });
}

// Settings of every document merged per field, later wins.
inline nlohmann::json MergedSettings(const std::vector<CatalogDocument>& documents)
{
    nlohmann::json merged = nlohmann::json::object();
    for (const auto& document : documents)
        if (const auto found = document.json.find("settings"); found != document.json.end()) MergeSettings(merged, *found);
    return merged;
}

// "Plugin.esm:3D295E" -> "3D295E:Plugin.esm", the spelling PerkCards uses for its card keys (hex upper-cased, plugin as
// written). nullopt when not a FormKey.
inline std::optional<std::string> HexPluginKey(std::string_view formKey)
{
    const auto parsed = ParseFormKey(formKey);
    if (!parsed) return std::nullopt;
    const auto colon = formKey.find(':');
    std::string hex;
    for (const char c : formKey.substr(colon + 1)) hex += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    while (hex.size() < 6) hex.insert(hex.begin(), '0');
    return hex + ":" + std::string(formKey.substr(0, colon));
}

}  // namespace b21tfa::catalog
