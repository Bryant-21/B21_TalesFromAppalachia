#pragma once
#include "fusionframework/VendorRules.h"

// Tales' answer for FusionFramework's quick trade (R) Trade): its own trade screens, a refusal where FO76 gates the trade,
// else the framework's barter. Ported from the TRADE perks it replaced: Tales FFF006 and FO76 4F5633, 5614E5, 59276C,
// 593DD5 and 5A11A2.
namespace b21tfa::quicktrade {
// The target, as Tales and its FO76 vendor keywords see it.
struct Vendor {
    bool ally{};         // a Tales ally (FFF101): its ALLY menu's Trade, recruitment-gated, is the only one
    bool talesScreen{};  // a bullion or Stamp vendor, the Purveyor, a MODUS terminal
    bool crater{}, foundation{}, wayward{}, waywardBlocked{};  // W05 keywords 5614E6, 59276B, 593DCF, block 59E145
    bool gold{}, stamps{};                                     // 5A11A1, 65D4C8
};

// The player's FO76 vendor perks: W05 reputation (tiers 1-6) and the special vendor perk 5A11A2 (gold and Stamps).
struct Access {
    bool crater{}, foundation{}, wayward{}, special{};
};

constexpr fusionframework::vendors::QuickTradeClaim Claim(const Vendor& vendor, const Access& access) noexcept
{
    using enum fusionframework::vendors::QuickTradeClaim;
    if (vendor.ally) return kRefuse;
    if (vendor.talesScreen) return kOpen;
    const bool gated = (vendor.crater && !access.crater) || (vendor.foundation && !access.foundation) ||
        (vendor.wayward && (!access.wayward || vendor.waywardBlocked)) || ((vendor.gold || vendor.stamps) && !access.special);
    return gated ? kRefuse : kNone;
}
}
