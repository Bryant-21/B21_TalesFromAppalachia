#pragma once
#include <array>
#include <cstdint>
#include <optional>

// Which FO76 effect keyword gives a spell which Pip-Boy icon, for Fusion HUD's
// GetItemIconID detour (HudProvider/PipboyHud.cpp spellIcon). No RE:: types here so this stays testable.
namespace b21tfa::pipboytabs::core {

inline constexpr std::uint8_t kSpelFormType = 0x19;  // RE::ENUM_FORM_ID::kSPEL

// Precedence order: the first keyword bit set (index order below) wins.
enum class EffectKeyword : std::uint8_t {
    kMutation = 0,
    kDisease,
    kHunger,
    kThirst,
    kAlcohol,
    kStealthBoy,
    kHealingFromItem,
    kChems,
};
inline constexpr std::size_t kEffectKeywordCount = 8;

inline constexpr std::array<std::uint32_t, kEffectKeywordCount> kEffectIcons{{
    1,     // kMutation: private kNone, tab-drawn DNA icon
    0x32,  // kDisease
    0x34,  // kHunger
    0x35,  // kThirst
    0x39,  // kAlcohol
    0x3A,  // kStealthBoy
    0x37,  // kHealingFromItem
    0x36,  // kChems
}};

// a_keywordMask bit i (EffectKeyword enum value) is set when the SPEL carries that keyword.
// Only formType kSPEL is admitted; everything else (including ALCH, which the engine's own
// jump table already classifies) returns nullopt so the caller falls through to the original.
inline std::optional<std::uint32_t> MatchEffectIcon(std::uint8_t a_formType, std::uint32_t a_keywordMask)
{
    if (a_formType != kSpelFormType) return std::nullopt;
    for (std::size_t i = 0; i < kEffectKeywordCount; ++i) {
        if (a_keywordMask & (1u << i)) return kEffectIcons[i];
    }
    return std::nullopt;
}
}
