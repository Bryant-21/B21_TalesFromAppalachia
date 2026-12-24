#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <nlohmann/json.hpp>

namespace b21tfa::ghoul {
struct Rules {
    float radiationFraction{};
    float feralMaximum{};
    float feralRate{};
    float teamFeralRate{};
    std::array<float, 4> thresholds{};

    bool Valid() const
    {
        if (!std::isfinite(radiationFraction) || radiationFraction <= 0 || radiationFraction > 1 ||
            !std::isfinite(feralMaximum) || feralMaximum <= 0 || !std::isfinite(feralRate) || feralRate <= 0 ||
            !std::isfinite(teamFeralRate) || teamFeralRate <= 0) return false;
        float previous{};
        for (auto threshold : thresholds) {
            if (!std::isfinite(threshold) || threshold <= previous || threshold > feralMaximum) return false;
            previous = threshold;
        }
        return thresholds.back() == feralMaximum;
    }
};

struct RadiationResult { float healing{}, glow{}; };
struct State {
    bool transformed{};
    bool questConsumed{};
    bool ownedFeralPerk{};
    unsigned appearance{}, eye{};
    float feral{};
    float glow{};
    // Persist leases with the state: FO4 saves modifiers, so load must not add them twice.
    std::array<float, 8> modifiers{};

    bool Become(const Rules& rules, unsigned level, bool questComplete, bool safe)
    {
        if (!rules.Valid() || transformed || questConsumed || level < 50 || !questComplete || !safe) return false;
        transformed = questConsumed = true;
        appearance = 1;
        feral = glow = 0;
        return true;
    }

    bool Reverse()
    {
        if (!transformed) return false;
        transformed = false;
        appearance = 0;
        feral = glow = 0;
        return true;
    }

    unsigned Tier(const Rules& rules) const
    {
        return transformed ? static_cast<unsigned>(std::count_if(rules.thresholds.begin(), rules.thresholds.end(),
            [&](float threshold) { return feral >= threshold; })) : 0;
    }

    float Reserve(const Rules& rules) const { return transformed ? 1 - std::clamp(feral / rules.feralMaximum, 0.0F, 1.0F) : -1; }

    void Tick(const Rules& rules, float seconds, bool active, bool moralSupport)
    {
        if (!transformed || !active || !std::isfinite(seconds) || seconds <= 0) return;
        feral = std::min(rules.feralMaximum, feral + seconds * (moralSupport ? rules.teamFeralRate : rules.feralRate));
    }

    // The 202/203 entries skip owners with an active ingestion or bonus-radiation effect, leaving the
    // default multiplier: no 0.35 scaling and no healing for that radiation.
    RadiationResult Radiate(const Rules& rules, float rads, float health, float maximum, bool ingested = false)
    {
        if (!transformed || !rules.Valid() || !std::isfinite(rads) || rads <= 0 ||
            !std::isfinite(health) || health <= 0 || !std::isfinite(maximum) || maximum <= 0) return {};
        const auto amount = ingested ? rads : rads * rules.radiationFraction;
        const auto healing = glow == 0 && !ingested ? std::min(amount, std::max(0.0F, maximum - health)) : 0.0F;
        const auto before = glow;
        glow = std::clamp(glow + amount - healing, 0.0F, maximum);
        return {healing, glow - before};
    }

    float Absorb(float damage)
    {
        if (!transformed || !std::isfinite(damage) || damage <= 0) return damage;
        const auto absorbed = std::min(damage, glow);
        glow -= absorbed;
        return damage - absorbed;
    }

    bool SpendGlow(float amount)
    {
        if (!transformed || !std::isfinite(amount) || amount <= 0 || glow < amount) return false;
        glow -= amount;
        return true;
    }

    void DrainGlow(float amount)
    {
        if (transformed && std::isfinite(amount) && amount > 0) glow = std::max(0.0F, glow - amount);
    }

    bool ReduceFeral(float amount)
    {
        if (!transformed || !std::isfinite(amount) || amount <= 0) return false;
        feral = std::max(0.0F, feral - amount);
        return true;
    }

    bool Chem(float recovery, float multiplier)
    {
        if (!transformed || !std::isfinite(recovery) || recovery <= 0 || !std::isfinite(multiplier) || multiplier < 1) return false;
        feral = std::max(0.0F, feral - recovery * multiplier);
        return true;
    }

    std::string Encode() const
    {
        return nlohmann::json{{"transformed", transformed}, {"quest_consumed", questConsumed},
            {"feral", feral}, {"glow", glow}, {"modifiers", modifiers}, {"owned_feral_perk", ownedFeralPerk},
            {"appearance", appearance}, {"eye", eye}}.dump();
    }

    static std::optional<State> Decode(std::string_view bytes)
    {
        try {
            const auto json = nlohmann::json::parse(bytes);
            State state;
            state.transformed = json.at("transformed").get<bool>();
            state.questConsumed = json.at("quest_consumed").get<bool>();
            state.ownedFeralPerk = json.value("owned_feral_perk", false);
            state.appearance = json.value("appearance", 0u);
            state.eye = json.value("eye", 0u);
            if (state.appearance > 2 || state.eye >= 4096 || (!state.transformed && state.appearance != 0)) return std::nullopt;
            state.feral = json.at("feral").get<float>();
            state.glow = json.at("glow").get<float>();
            if (json.at("modifiers").size() != state.modifiers.size()) return std::nullopt;
            state.modifiers = json.at("modifiers").get<decltype(modifiers)>();
            if ((state.transformed && !state.questConsumed) || !std::isfinite(state.feral) || state.feral < 0 ||
                !std::isfinite(state.glow) || state.glow < 0 ||
                (!state.transformed && (state.feral != 0 || state.glow != 0)) ||
                std::ranges::any_of(state.modifiers, [](float value) { return !std::isfinite(value); })) return std::nullopt;
            return state;
        } catch (const nlohmann::json::exception&) { return std::nullopt; }
    }
};
}
