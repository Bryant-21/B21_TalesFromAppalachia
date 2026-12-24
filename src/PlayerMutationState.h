#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace b21tfa::playermutations {
enum class Mutation : std::uint8_t {
    AdrenalReaction, BirdBones, Carnivore, Chameleon, EagleEyes, EggHead,
    ElectricallyCharged, Empath, Grounded, HealingFactor, Herbivore, HerdMentality,
    Marsupial, PlagueWalker, ScalySkin, SpeedDemon, Talons, TwistedMuscles, UnstableIsotope,
    Count
};
constexpr std::size_t kCount = static_cast<std::size_t>(Mutation::Count);
constexpr std::uint32_t kAll = (1U << kCount) - 1;
constexpr std::size_t Index(Mutation mutation) { return static_cast<std::size_t>(mutation); }
constexpr std::uint32_t Bit(Mutation mutation) { return 1U << Index(mutation); }

struct State {
    std::uint32_t owned{};
    bool starched{};
    std::array<float, kCount> serumSeconds{};
    float radXSeconds{};
    float radiationRemainder{};
    float acquisitionCooldown{};
    std::uint32_t kills{};
    float killSeconds{};
    float sustenancePenaltyDays{};

    bool Has(Mutation mutation) const { return (owned & Bit(mutation)) != 0; }
    bool Positive(Mutation mutation) const { return Has(mutation) && radXSeconds == 0; }
    bool Negative(Mutation mutation) const { return Positive(mutation) && serumSeconds[Index(mutation)] == 0; }
    unsigned Count() const { return std::popcount(owned); }

    std::uint32_t Candidates() const
    {
        auto candidates = kAll & ~owned;
        if (Has(Mutation::Carnivore)) candidates &= ~Bit(Mutation::Herbivore);
        if (Has(Mutation::Herbivore)) candidates &= ~Bit(Mutation::Carnivore);
        return candidates;
    }

    bool Add(Mutation mutation, bool serum)
    {
        if (Index(mutation) >= kCount) return false;
        if (!Has(mutation) && !(Candidates() & Bit(mutation))) return false;
        owned |= Bit(mutation);
        if (serum) serumSeconds[Index(mutation)] = 3600;
        return true;
    }

    void Remove(Mutation mutation)
    {
        owned &= ~Bit(mutation);
        serumSeconds[Index(mutation)] = 0;
        if (mutation == Mutation::AdrenalReaction) { kills = 0; killSeconds = 0; }
    }

    static std::optional<Mutation> Choose(std::uint32_t candidates, unsigned ordinal)
    {
        for (unsigned i = 0; i < kCount; ++i) {
            if ((candidates & (1U << i)) && ordinal-- == 0) return static_cast<Mutation>(i);
        }
        return {};
    }

    template<class Random>
    std::optional<Mutation> Radiation(float rads, unsigned level, bool protectedGenes, Random&& random)
    {
        if (!std::isfinite(rads) || rads <= 0 || level < 5 || starched || protectedGenes || acquisitionCooldown > 0)
            return {};
        radiationRemainder += rads;
        while (radiationRemainder >= 5) {
            radiationRemainder -= 5;
            const auto candidates = Candidates();
            if (!candidates) { radiationRemainder = 0; break; }
            if (random(100) >= 5) continue;
            auto mutation = Choose(candidates, random(std::popcount(candidates)));
            Add(*mutation, false);
            acquisitionCooldown = 300;
            radiationRemainder = 0;
            return mutation;
        }
        return {};
    }

    template<class Random>
    std::optional<Mutation> Cure(float chance, bool protectedGenes, Random&& random)
    {
        if (starched || protectedGenes || !owned || random(100) >= chance) return {};
        auto mutation = Choose(owned, random(Count()));
        Remove(*mutation);
        return mutation;
    }

    void Tick(float seconds)
    {
        if (!std::isfinite(seconds) || seconds <= 0) return;
        const auto tick = [seconds](float& remaining) { remaining = std::max(0.0F, remaining - seconds); };
        for (auto& remaining : serumSeconds) tick(remaining);
        tick(radXSeconds);
        tick(acquisitionCooldown);
        tick(killSeconds);
        if (killSeconds == 0) kills = 0;
    }

    void Kill()
    {
        if (!Positive(Mutation::AdrenalReaction)) return;
        kills = std::min(10U, kills + 1);
        killSeconds = 30;
    }

    void Moving(float gameDays, float penalty)
    {
        if (Negative(Mutation::SpeedDemon) && std::isfinite(gameDays) && gameDays > 0)
            sustenancePenaltyDays = std::min(365.0F, sustenancePenaltyDays + gameDays * penalty);
    }

    float HungerMultiplier(float elapsedGameDays)
    {
        if (!std::isfinite(elapsedGameDays) || elapsedGameDays <= 0) return 1;
        const auto multiplier = 1 + std::clamp(sustenancePenaltyDays / elapsedGameDays, 0.0F, .5F);
        sustenancePenaltyDays = 0;
        return multiplier;
    }

    std::vector<std::uint8_t> Encode() const
    {
        std::vector<std::uint8_t> bytes;
        const auto write = [&](std::uint32_t value) {
            for (unsigned shift = 0; shift < 32; shift += 8) bytes.push_back(static_cast<std::uint8_t>(value >> shift));
        };
        write(owned); write(starched ? 1 : 0);
        for (auto value : serumSeconds) write(std::bit_cast<std::uint32_t>(value));
        for (auto value : {radXSeconds, radiationRemainder, acquisitionCooldown, killSeconds}) write(std::bit_cast<std::uint32_t>(value));
        write(kills);
        write(std::bit_cast<std::uint32_t>(sustenancePenaltyDays));
        return bytes;
    }

    static std::optional<State> Decode(std::span<const std::uint8_t> bytes)
    {
        if (bytes.size() != (kCount + 8) * 4) return {};
        std::size_t cursor = 0;
        const auto read = [&]() {
            std::uint32_t value = 0;
            for (unsigned shift = 0; shift < 32; shift += 8) value |= std::uint32_t(bytes[cursor++]) << shift;
            return value;
        };
        State state;
        state.owned = read();
        const auto genes = read();
        if ((state.owned & ~kAll) || genes > 1 || (state.Has(Mutation::Carnivore) && state.Has(Mutation::Herbivore))) return {};
        state.starched = genes != 0;
        for (auto& value : state.serumSeconds) value = std::bit_cast<float>(read());
        for (auto* value : {&state.radXSeconds, &state.radiationRemainder, &state.acquisitionCooldown, &state.killSeconds})
            *value = std::bit_cast<float>(read());
        state.kills = read();
        state.sustenancePenaltyDays = std::bit_cast<float>(read());
        const auto valid = [](float value, float maximum) { return std::isfinite(value) && value >= 0 && value <= maximum; };
        for (std::size_t i = 0; i < kCount; ++i)
            if (!valid(state.serumSeconds[i], 3600) || (!(state.owned & (1U << i)) && state.serumSeconds[i] != 0)) return {};
        if (!valid(state.radXSeconds, 600) || !valid(state.radiationRemainder, 4.999999F) ||
            !valid(state.acquisitionCooldown, 300) || !valid(state.killSeconds, 30) || state.kills > 10 ||
            !valid(state.sustenancePenaltyDays, 365)) return {};
        return state;
    }
};
}
