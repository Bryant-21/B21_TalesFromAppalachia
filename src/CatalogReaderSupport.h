#pragma once

#include "CatalogMergeRules.h"
#include "FormLookup.h"
#include "PluginCatalog.h"
#include "PluginCatalogRules.h"

#include <initializer_list>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Engine-side glue shared by the migrated catalog readers (needs the pch for RE:: and spdlog).
namespace b21tfa::catalog {

// LoadDocuments(feature) minus the documents whose "version" the reader does not know.
inline std::vector<CatalogDocument> KnownDocuments(std::string_view feature, int knownVersion)
{
    auto documents = LoadDocuments(feature);
    std::erase_if(documents, [&](const CatalogDocument& document) {
        const auto version = document.json.find("version");
        if (version != document.json.end() && version->is_number_integer() && version->get<int>() == knownVersion) return false;
        spdlog::warn("plugin catalog: {}/{}.json has unsupported version; skipped", feature, document.plugin);
        return true;
    });
    return documents;
}

// "Plugin.esm:HEX" -> the loaded form, or nullptr when malformed or the plugin is not loaded.
inline RE::TESForm* ResolveFormKey(const nlohmann::json& value)
{
    if (!value.is_string()) return nullptr;
    const auto key = ParseFormKey(value.get_ref<const std::string&>());
    return key ? forms::LookupForm(key->id, key->plugin) : nullptr;
}

template <class T>
T* ResolveFormKey(const nlohmann::json& value)
{
    auto* form = ResolveFormKey(value);
    if (!form) return nullptr;
    if constexpr (T::FORM_ID == RE::ENUM_FORM_ID::kNONE) return form->As<T>();
    else return form->Is(T::FORM_ID) ? form->As<T>() : nullptr;
}

}  // namespace b21tfa::catalog
