#pragma once

#include "PerkCardState.h"

#include <array>
#include <cmath>
#include <optional>

namespace b21tfa::perkcards {

struct PackSlot {
    std::array<double, 3> rarityThresholds{};
    std::array<double, 3> foilChances{};
    bool operator==(const PackSlot&) const = default;
};

struct PackDefinition {
    std::array<std::vector<std::string>, 3> rarityCards;
    std::vector<PackSlot> slots;
    std::vector<std::pair<std::uint16_t, std::uint8_t>> levelOffsets;

    bool Valid(const Catalog& catalog) const
    {
        if (slots.empty() || slots.size() > 32 || levelOffsets.empty()) return false;
        for (const auto& cards : rarityCards) {
            if (cards.empty()) return false;
            std::set<std::string> unique;
            for (const auto& key : cards)
                if (!catalog.cards.contains(key) || !unique.insert(key).second) return false;
        }
        std::set<std::string> assigned;
        for (const auto& cards : rarityCards)
            for (const auto& key : cards)
                if (!assigned.insert(key).second) return false;
        for (const auto& [key, card] : catalog.cards)
            if (card.race != 2 && !assigned.contains(key)) return false;
        for (const auto& slot : slots) {
            double previous{};
            bool ended{};
            for (double threshold : slot.rarityThresholds) {
                if (!std::isfinite(threshold) || threshold < 0.0 || threshold > 1.0) return false;
                if (threshold == 0.0) { ended = previous > 0.0; continue; }
                if (ended || threshold < previous) return false;
                previous = threshold;
            }
            if (std::abs(previous - 1.0) > 0.000001) return false;
            for (double chance : slot.foilChances)
                if (!std::isfinite(chance) || chance < 0.0 || chance > 1.0) return false;
        }
        std::uint16_t previousLevel{};
        for (const auto& [level, offset] : levelOffsets) {
            if (!level || level <= previousLevel || offset > 64) return false;
            previousLevel = level;
        }
        return true;
    }

    std::uint8_t LevelOffset(std::uint32_t level) const
    {
        if (level <= levelOffsets.front().first) return levelOffsets.front().second;
        for (std::size_t index = 1; index < levelOffsets.size(); ++index) {
            const auto [rightLevel, rightOffset] = levelOffsets[index];
            const auto [leftLevel, leftOffset] = levelOffsets[index - 1];
            if (level > rightLevel) continue;
            const double position = double(level - leftLevel) / double(rightLevel - leftLevel);
            return static_cast<std::uint8_t>(std::lround(std::lerp(double(leftOffset), double(rightOffset), position)));
        }
        return levelOffsets.back().second;
    }
};

class PackRandom {
public:
    explicit PackRandom(std::uint64_t seed) : state_(seed) {}

    std::uint64_t Next()
    {
        auto value = (state_ += 0x9E3779B97F4A7C15ULL);
        value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
        value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
        return value ^ (value >> 31);
    }

    double Unit() { return static_cast<double>(Next() >> 11) * (1.0 / 9007199254740992.0); }

    std::size_t Index(std::size_t size)
    {
        const auto bound = static_cast<std::uint64_t>(size);
        const auto limit = UINT64_MAX - UINT64_MAX % bound;
        std::uint64_t value;
        do value = Next(); while (value >= limit);
        return static_cast<std::size_t>(value % bound);
    }

private:
    std::uint64_t state_;
};

inline std::uint32_t PackMaximumLevel(const PackDefinition& pack, std::uint32_t level)
{
    return static_cast<std::uint32_t>(std::min<std::uint64_t>(65535, std::uint64_t(level) + pack.LevelOffset(level)));
}

inline std::vector<std::string> EligiblePackCards(const PackDefinition& pack, const Catalog& catalog,
    std::size_t rarity, std::uint32_t level)
{
    std::vector<std::string> result;
    if (rarity >= pack.rarityCards.size()) return result;
    const auto maximumLevel = PackMaximumLevel(pack, level);
    for (const auto& key : pack.rarityCards[rarity]) {
        const auto found = catalog.cards.find(key);
        if (found != catalog.cards.end() && found->second.minLevel <= maximumLevel &&
            !found->second.ranks.empty() && !found->second.ranks[0].perk.empty()) result.push_back(key);
    }
    return result;
}

inline bool CanDrawPack(const PackDefinition& pack, const Catalog& catalog, std::uint32_t level)
{
    if (!pack.Valid(catalog)) return false;
    for (const auto& slot : pack.slots) {
        bool eligible{};
        for (std::size_t rarity = 0; rarity < slot.rarityThresholds.size(); ++rarity)
            if (slot.rarityThresholds[rarity] > 0.0 && !EligiblePackCards(pack, catalog, rarity, level).empty())
                eligible = true;
        if (!eligible) return false;
    }
    return true;
}

inline std::optional<std::vector<std::pair<std::string, bool>>> DrawPacks(const PackDefinition& pack,
    const Catalog& catalog, std::uint32_t level, std::uint32_t count, std::uint64_t seed)
{
    if (!count || !CanDrawPack(pack, catalog, level) || count > kMaxCopies / pack.slots.size()) return std::nullopt;
    PackRandom random(seed);
    std::vector<std::pair<std::string, bool>> result;
    result.reserve(count * pack.slots.size());
    for (std::uint32_t packIndex = 0; packIndex < count; ++packIndex) {
        for (const auto& slot : pack.slots) {
            const auto roll = random.Unit();
            std::optional<std::size_t> rarity;
            for (std::size_t index = 0; index < slot.rarityThresholds.size(); ++index) {
                const auto threshold = slot.rarityThresholds[index];
                if (threshold > 0.0 && roll < threshold) { rarity = index; break; }
            }
            if (!rarity) return std::nullopt;
            auto eligible = EligiblePackCards(pack, catalog, *rarity, level);
            if (eligible.empty()) return std::nullopt;
            const auto& key = eligible[random.Index(eligible.size())];
            result.emplace_back(key, random.Unit() < slot.foilChances[*rarity]);
        }
    }
    return result;
}

}
