#pragma once
// Engine-free helpers for the HUD data Tales hands Fusion HUD (HudProvider/) and its own overlays.
#include "fusionhud/HudExtras.h"

#include <string>
#include <string_view>

namespace b21tfa::hudrules {
namespace hud = fusionui::screens::hud;

// A translated Scaleform key, or `fallback` while the table lacks it (Translate hands the key back).
inline std::string Label(std::string_view translated, std::string_view key, std::string_view fallback)
{
    return translated.empty() || translated == key ? std::string(fallback) : std::string(translated);
}

// CurrencyNotifications' currency slots as fusionui icon keys.
inline std::string CurrencyKey(unsigned slot)
{
    static constexpr std::string_view kKeys[]{"currency.caps.hud", "currency.scrip", "currency.bullion", "currency.stamps",
                                              "currency.treasurynote", "currency.badge", "currency.badge", "currency.perkcoin",
                                              "currency.perkpack"};
    return slot < std::size(kKeys) ? std::string(kKeys[slot]) : std::string("currency.caps.hud");
}
}
