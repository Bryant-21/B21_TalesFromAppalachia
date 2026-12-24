#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace b21tfa::leveled::save {

inline constexpr std::uint32_t kRollsTag = 0x45414654;     // "TFAE"
inline constexpr std::uint32_t kDisabledTag = 0x44414654;  // "TFAD"
inline constexpr std::uint32_t kVersion = 1;

struct SavedRoll {
    std::uint32_t location{};
    double rolledAtHours{};
    std::array<std::uint32_t, 5> keywords{};  // per ESS axis; 0 = nothing rolled
};

inline constexpr std::size_t kWordsPerRoll = 8;

inline std::vector<std::uint32_t> EncodeRolls(std::span<const SavedRoll> rolls)
{
    std::vector<std::uint32_t> words{static_cast<std::uint32_t>(rolls.size())};
    for (const auto& roll : rolls) {
        const auto bits = std::bit_cast<std::uint64_t>(roll.rolledAtHours);
        words.push_back(roll.location);
        words.push_back(static_cast<std::uint32_t>(bits));
        words.push_back(static_cast<std::uint32_t>(bits >> 32));
        words.insert(words.end(), roll.keywords.begin(), roll.keywords.end());
    }
    return words;
}

inline std::optional<std::vector<SavedRoll>> DecodeRolls(std::span<const std::uint32_t> words)
{
    if (words.empty() || words.size() != 1 + static_cast<std::size_t>(words[0]) * kWordsPerRoll) return std::nullopt;
    std::vector<SavedRoll> rolls(words[0]);
    for (std::size_t row = 0; row < rolls.size(); ++row) {
        const auto* word = words.data() + 1 + row * kWordsPerRoll;
        rolls[row].location = word[0];
        rolls[row].rolledAtHours =
            std::bit_cast<double>(static_cast<std::uint64_t>(word[1]) | static_cast<std::uint64_t>(word[2]) << 32);
        std::copy(word + 3, word + kWordsPerRoll, rolls[row].keywords.begin());
    }
    return rolls;
}

inline std::vector<std::uint32_t> EncodeDisabled(std::span<const std::uint32_t> refs)
{
    std::vector<std::uint32_t> words{static_cast<std::uint32_t>(refs.size())};
    words.insert(words.end(), refs.begin(), refs.end());
    return words;
}

inline std::optional<std::vector<std::uint32_t>> DecodeDisabled(std::span<const std::uint32_t> words)
{
    if (words.empty() || words.size() != 1 + static_cast<std::size_t>(words[0])) return std::nullopt;
    return std::vector<std::uint32_t>(words.begin() + 1, words.end());
}

}
