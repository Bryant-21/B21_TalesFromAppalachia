#pragma once

#include "PerkCardState.h"
#include <cmath>
#include <nlohmann/json.hpp>
#include <string_view>

namespace b21tfa::perkcards {

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Copy, id, card, rank, foil)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(VanillaSnapshot, perks, baseSpecial, perkPoints)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Loadout, allocation, equipped)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(State, initialized, active, highestLevel, picks, specialPoints, bonusPoints, packs, rewardPacks,
    nextID, allocation, bonuses, legendaryBonuses, vanilla, effectBaseline, appliedPerks, companionChoices, sharedCards, owned, equipped, loadouts, activeLoadout, lastPack, revision, suppressPackPrompt)

constexpr std::uint32_t kSaveTag = 0x50434453;
constexpr std::uint32_t kSaveVersion = 5;
constexpr std::size_t kMaxSaveBytes = 16 * 1024 * 1024;

inline std::string Encode(const State& state)
{
    return nlohmann::json{{"schema_version", kSaveVersion}, {"state", state}}.dump();
}

inline std::optional<State> Decode(std::string_view bytes, const Catalog& catalog)
{
    if (bytes.empty() || bytes.size() > kMaxSaveBytes) return std::nullopt;
    try {
        const auto json = nlohmann::json::parse(bytes);
        const auto version = json.at("schema_version");
        if (version != 1 && version != 2 && version != 3 && version != 4 && version != kSaveVersion) return std::nullopt;
        auto raw = json.at("state");
        if (version < 4) raw["suppressPackPrompt"] = false;
        if (version < 5) {
            raw["companionChoices"] = nlohmann::json::array();
            raw["sharedCards"] = nlohmann::json::object();
        }
        if (version == 1 || version == 2) raw["activeLoadout"] = "";
        if (json.at("schema_version") == 1) {
            raw["bonusPoints"] = 0;
            raw["effectBaseline"] = nlohmann::json::object();
            raw["appliedPerks"] = nlohmann::json::object();
            raw["legendaryBonuses"] = Special{};
        }
        const auto state = raw.get<State>();
        // Narrow integer conversions otherwise wrap malformed input into valid state.
        if (nlohmann::json(state) != raw || !state.Valid(catalog)) return std::nullopt;
        for (float value : state.vanilla.baseSpecial)
            if (!std::isfinite(value)) return std::nullopt;
        for (const auto& [key, rank] : state.vanilla.perks)
            if (key.empty() || key.size() > 255) return std::nullopt;
        for (const auto* perks : {&state.effectBaseline, &state.appliedPerks})
            for (const auto& [key, rank] : *perks)
                if (key.empty() || key.size() > 255) return std::nullopt;
        return state;
    } catch (const nlohmann::json::exception&) {
        return std::nullopt;
    }
}

}
