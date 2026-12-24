#pragma once

#include "NukeZoneState.h"

#include <nlohmann/json.hpp>
#include <utility>

namespace b21tfa::nukes {
inline nlohmann::json UpgradeLegacyJournal(nlohmann::json saved)
{
    // Early saves used an array under the same version-1 record tag.
    if (saved.is_array()) {
        const bool active = !saved.empty();
        saved = {{"changes", std::move(saved)}, {"clock", 0.0}, {"active", active}};
    }
    for (auto& row : saved.at("changes")) {
        if (row.is_array() && row.size() == 6) row.push_back(false);
        if (row.is_array() && row.size() == 7) row.push_back(kRepickNone);
    }
    if (!saved.contains("zones")) saved["zones"] = nlohmann::json::array();
    return saved;
}
}
