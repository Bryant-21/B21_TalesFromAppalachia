#pragma once

#include "fusionframework/PluginCatalog.h"
#include "PluginCatalogRules.h"

namespace b21tfa::catalog {

// Documents of Data/F4SE/Plugins/B21_TalesFromAppalachia/<feature>/ whose plugin is active, in load
// order. Unparseable files are logged and skipped; a missing folder yields an empty list.
// Call at kGameDataReady or later.
inline std::vector<CatalogDocument> LoadDocuments(std::string_view feature)
{
    return ::fusionframework::catalog::LoadDocuments("B21_TalesFromAppalachia", feature);
}

// `section` of the SeventySix.esm document, or nullptr. Other documents that supply it are logged
// and ignored.
const nlohmann::json* SeventySixOnly(const std::vector<CatalogDocument>& documents, std::string_view section);

}  // namespace b21tfa::catalog
