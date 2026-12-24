#include "pch.h"
#include "PluginCatalog.h"

namespace b21tfa::catalog {

const nlohmann::json* SeventySixOnly(const std::vector<CatalogDocument>& documents, std::string_view section)
{
    const nlohmann::json* owner = nullptr;
    for (const auto& document : documents) {
        const auto found = document.json.find(std::string(section));
        if (found == document.json.end()) continue;
        if (LowerAscii(document.plugin) == "seventysix.esm") {
            owner = &*found;
        } else {
            spdlog::warn("plugin catalog: section '{}' is SeventySix.esm-only; ignoring {}", section, document.plugin);
        }
    }
    return owner;
}

}  // namespace b21tfa::catalog
