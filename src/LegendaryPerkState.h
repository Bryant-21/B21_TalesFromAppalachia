#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cmath>
#include <limits>
#include <optional>
#include <span>
#include <string_view>
#include "LegendaryPerkCatalog.h"

namespace b21tfa::legendary {

inline constexpr std::size_t kCardCount = kCards.size();
// Versions 1 and 2 saved the 26 cards that preceded the ghoul cards.
inline constexpr std::size_t kLegacyCardCount = 26;
inline constexpr std::uint32_t kStateVersion = 3;
inline constexpr std::array<std::uint32_t, 6> kSlotLevels{50, 75, 100, 150, 200, 300};
inline constexpr std::array<std::uint32_t, 3> kUpgradeCosts{50, 100, 150};

constexpr std::size_t EncodedSize(std::size_t cards) { return 4 + 4 + cards + 6 + 4 + 4; }

inline bool RaceEligible(std::size_t card, bool ghoul)
{
    return card < kCardCount && (kCards[card].race == Race::Any || kCards[card].race == (ghoul ? Race::Ghoul : Race::Human));
}

struct State {
    std::uint32_t coins{};
    std::uint32_t highestLevel{1};
    std::array<std::uint8_t, kCardCount> ranks{};
    std::array<std::uint8_t, 6> slots{};
    float retributionRemaining{};
    std::uint32_t retributionRank{};

    std::array<std::uint8_t, EncodedSize(kCardCount)> Encode() const
    {
        std::array<std::uint8_t, EncodedSize(kCardCount)> bytes{};
        std::size_t offset = 0;
        auto number = [&](std::uint32_t value) {
            for (unsigned shift = 0; shift < 32; shift += 8) bytes[offset++] = static_cast<std::uint8_t>(value >> shift);
        };
        number(coins);
        number(highestLevel);
        for (auto rank : ranks) bytes[offset++] = rank;
        for (auto slot : slots) bytes[offset++] = slot;
        number(std::bit_cast<std::uint32_t>(retributionRemaining));
        number(retributionRank);
        return bytes;
    }

    static std::optional<State> Decode(std::span<const std::uint8_t> bytes, std::uint32_t version)
    {
        const auto cards = version >= 3 ? kCardCount : kLegacyCardCount;
        if (version < 1 || version > kStateVersion || bytes.size() != EncodedSize(cards)) return std::nullopt;
        State result;
        std::size_t offset = 0;
        auto number = [&]() {
            std::uint32_t value = 0;
            for (unsigned shift = 0; shift < 32; shift += 8) value |= static_cast<std::uint32_t>(bytes[offset++]) << shift;
            return value;
        };
        result.coins = number();
        result.highestLevel = number();
        for (std::size_t card = 0; card < cards; ++card) result.ranks[card] = bytes[offset++];
        for (auto& slot : result.slots) {
            slot = bytes[offset++];
            if (slot > cards) return std::nullopt;
        }
        result.retributionRemaining = std::bit_cast<float>(number());
        result.retributionRank = number();
        return result.Valid() ? std::optional<State>(result) : std::nullopt;
    }

    std::uint8_t Rank(std::string_view key) const
    {
        for (std::size_t i = 0; i < kCardCount; ++i)
            if (key == kCards[i].key && Equipped(i)) return ranks[i] + 1;
        return 0;
    }

    bool PruneForGhoul(bool ghoul)
    {
        const auto end = std::remove_if(slots.begin(), slots.end(),
            [ghoul](auto slot) { return slot != 0 && !RaceEligible(slot - 1, ghoul); });
        const bool changed = end != slots.end();
        std::fill(end, slots.end(), 0);
        return changed;
    }

    void Award(std::uint64_t earned)
    {
        coins = static_cast<std::uint32_t>(std::min<std::uint64_t>(
            std::numeric_limits<std::uint32_t>::max(), coins + earned));
    }

    bool Credit(std::uint32_t earned)
    {
        if (!earned || earned > UINT32_MAX - coins) return false;
        coins += earned;
        return true;
    }

    bool ObserveLevel(std::uint32_t level)
    {
        if (level > 65535 || level <= highestLevel) return false;
        Award(2ULL * (level - highestLevel));
        highestLevel = level;
        return true;
    }

    // Version 1 awarded nothing below level 50, so a record still at 49 was never paid.
    void UpgradeFromVersion1()
    {
        if (highestLevel == 49) highestLevel = 1;
        else Award(2ULL * 48);
    }

    std::size_t UnlockedSlots(std::uint32_t level) const
    {
        return static_cast<std::size_t>(std::count_if(kSlotLevels.begin(), kSlotLevels.end(),
            [level](auto threshold) { return level >= threshold; }));
    }

    std::size_t EquippedCount() const
    {
        return static_cast<std::size_t>(std::count_if(slots.begin(), slots.end(),
            [](auto card) { return card != 0; }));
    }

    bool Equipped(std::size_t card) const
    {
        return card < kCardCount && std::find(slots.begin(), slots.end(), card + 1) != slots.end();
    }

    bool Equip(std::size_t card, std::uint32_t level)
    {
        if (card >= kCardCount || Equipped(card) || EquippedCount() >= UnlockedSlots(level)) return false;
        slots[EquippedCount()] = static_cast<std::uint8_t>(card + 1);
        return true;
    }

    bool Unequip(std::size_t card, std::uint32_t cost)
    {
        if (!Equipped(card) || coins < cost) return false;
        auto position = std::find(slots.begin(), slots.end(), card + 1);
        std::move(position + 1, slots.end(), position);
        slots.back() = 0;
        coins -= cost;
        return true;
    }

    bool Upgrade(std::size_t card)
    {
        if (!Equipped(card) || ranks[card] >= kUpgradeCosts.size()) return false;
        const auto cost = kUpgradeCosts[ranks[card]];
        if (coins < cost) return false;
        coins -= cost;
        ++ranks[card];
        return true;
    }

    bool Valid() const
    {
        if (highestLevel < 1 || highestLevel > 65535) return false;
        if (!std::isfinite(retributionRemaining) || retributionRemaining < 0 || retributionRemaining > 15 ||
            retributionRank > 4) return false;
        if (std::any_of(ranks.begin(), ranks.end(), [](auto rank) { return rank > 3; })) return false;
        std::array<bool, kCardCount> seen{};
        bool emptySeen = false;
        for (auto card : slots) {
            if (card == 0) {
                emptySeen = true;
            } else {
                if (emptySeen || card > kCardCount || seen[card - 1]) return false;
                seen[card - 1] = true;
            }
        }
        return EquippedCount() <= UnlockedSlots(highestLevel);
    }
};

}
