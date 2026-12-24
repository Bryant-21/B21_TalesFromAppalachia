#pragma once

#include "PerkCardCombatRules.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

// Strengths of item effects FO4's engine cannot work out. No RE types.
namespace b21tfa::itemeffects {

struct Input {
    std::uint32_t engine{};
    std::string form, name;
};
struct Effect {
    unsigned index{};
    std::string stat;  // empty: the effect's own actor value
    bool negative{};
    float magnitude{};
    std::optional<Input> input;
    std::vector<std::pair<float, float>> curve;
};

inline std::vector<Effect> ParseEffects(const nlohmann::json& rows)
{
    std::vector<Effect> effects;
    for (const auto& row : rows) {
        Effect effect;
        effect.index = row.at("index").get<unsigned>();
        if (const auto& stat = row.at("stat"); !stat.is_null()) effect.stat = stat.get<std::string>();
        effect.negative = row.at("negative").get<bool>();
        if (const auto input = row.find("input"); input != row.end()) {
            effect.input.emplace();
            if (const auto engine = input->find("engine"); engine != input->end()) effect.input->engine = engine->get<std::uint32_t>();
            else {
                effect.input->form = input->at("form").get<std::string>();
                effect.input->name = catalog::ValueOr(*input, "name", "");
            }
            if (const auto& curve = row.at("curve"); !curve.is_null()) effect.curve = curve.get<decltype(effect.curve)>();
        } else {
            effect.magnitude = row.at("magnitude").get<float>();
        }
        effects.push_back(std::move(effect));
    }
    return effects;
}

inline std::optional<float> Strength(const Effect& effect, std::optional<float> input)
{
    if (!effect.input) return effect.magnitude;
    if (!input || !std::isfinite(*input)) return std::nullopt;
    return effect.curve.empty() ? *input : perkcombat::Curve(effect.curve, *input);
}

inline float Signed(const Effect& effect, float strength) { return effect.negative ? -strength : strength; }

inline float MaximumStrength(const Effect& effect, float current)
{
    return effect.curve.empty() ? current : std::ranges::max_element(effect.curve, {}, &std::pair<float, float>::second)->second;
}

// Needs count up as they worsen; each of four equal steps still unspent is one tier.
inline unsigned TiersLeft(float fraction, float step)
{
    unsigned tiers{};
    for (unsigned i = 1; i <= 4; ++i) tiers += 1 - fraction <= step * i + 0.0001F;
    return tiers;
}

using CardRanks = std::map<std::string, std::uint8_t>;

// An item that grants several perks of one card grants that many ranks.
inline CardRanks GrantedRanks(const nlohmann::json& perks, const nlohmann::json& cards)
{
    CardRanks ranks;
    for (const auto& card : cards)
        for (const auto& rank : card.at("ranks"))
            if (std::ranges::find(perks, rank.at("source_perk")) != perks.end()) ++ranks[card.at("key").get<std::string>()];
    return ranks;
}

}
