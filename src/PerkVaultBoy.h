#pragma once

#include <string_view>

namespace RE { class BGSPerk; }

// FO76's HUD perk Vault Boy popups, shown through FO4's own HUD perk Vault Boy queue.
namespace b21tfa::perkvaultboy {
void Install();
void BeforeLoad();
// Popup name, e.g. "Serendipity"; clips the conversion did not produce are ignored.
// minimumCooldown lengthens the clip's repeat delay for procs that fire continuously.
void Show(std::string_view clip, double minimumCooldown = 0);
// The perk's FO76 activation icon and sound (PRFI/PRFS), which FO4 PERK records cannot hold.
void ShowPerk(const RE::BGSPerk* perk);
// The same, by FO76 source perk key ("04A0B0:SeventySix.esm") as Tales' perk-card catalogs name ranks.
void ShowSourcePerk(std::string_view source);
}
