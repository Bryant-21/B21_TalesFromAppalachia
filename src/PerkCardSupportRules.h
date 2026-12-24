#pragma once
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>
#include <nlohmann/json.hpp>

namespace b21tfa::perksupport {
using CardRanks = std::map<std::string, std::uint8_t>;
inline constexpr std::string_view kHealingHands = "38AB8C:SeventySix.esm";
inline constexpr std::string_view kInjector = "38AB8D:SeventySix.esm";
inline constexpr std::string_view kRevenant = "397CB8:SeventySix.esm";
inline constexpr std::string_view kQuackSurgeon = "1287A0:SeventySix.esm";
inline constexpr std::string_view kDryNurse = "3BD592:SeventySix.esm";

inline unsigned Rank(const CardRanks& ranks, std::string_view key)
{
    const auto found = ranks.find(std::string(key));
    return found == ranks.end() ? 0 : found->second;
}

struct ReviveBonuses {
    bool fullHealth{}, injector{}, revenant{};
};

inline ReviveBonuses PlanRevive(const CardRanks& ranks, float revenantMagnitude)
{
    return {Rank(ranks, kHealingHands) != 0, Rank(ranks, kInjector) != 0,
        Rank(ranks, kRevenant) != 0 && std::isfinite(revenantMagnitude) && revenantMagnitude <= 1};
}

inline bool KeepStimpak(unsigned rank, float percent, bool stimpak, bool manualRevive)
{
    return rank != 0 && stimpak && manualRevive && std::isfinite(percent) && percent >= 0 && percent <= 50;
}

inline bool ReviveCompleted(bool used, bool accepted, unsigned lifeState, bool dead, bool disabled, bool member)
{
    return used && accepted && lifeState == 0 && !dead && !disabled && member;
}

struct SavedAction {
    unsigned target{}, selected{};
    bool liquor{}, accepted{};
};

inline std::vector<SavedAction> ReadActions(const nlohmann::json& data)
{
    if (!data.is_array() || data.size() > 256) throw std::runtime_error("invalid pending revives");
    std::vector<SavedAction> actions;
    std::map<unsigned, bool> targets;
    for (const auto& row : data) {
        if (!row.is_array() || row.size() != 4) throw std::runtime_error("invalid pending revive");
        const auto id = [](const nlohmann::json& value) {
            if ((!value.is_number_integer() && !value.is_number_unsigned()) || value.get<double>() < 1 ||
                value.get<double>() > UINT32_MAX) throw std::runtime_error("invalid pending revive form");
            return value.get<unsigned>();
        };
        SavedAction action{id(row[0]), id(row[1]), row[2].get<bool>(), row[3].get<bool>()};
        if (!targets.emplace(action.target, true).second) throw std::runtime_error("duplicate pending revive");
        actions.push_back(action);
    }
    return actions;
}

inline float RevenantMultiplier(float magnitude, float elapsed, float duration, bool active)
{
    if (!active || !std::isfinite(magnitude) || magnitude <= 0 || !std::isfinite(elapsed) || elapsed < 0 ||
        !std::isfinite(duration) || duration <= 0 || elapsed >= duration) return 1;
    return 1 + magnitude / 100;
}
}
