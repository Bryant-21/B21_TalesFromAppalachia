#pragma once

#include <vector>

namespace RE { class BGSPerk; }

namespace b21tfa::perkcards::gates {
// The vanilla chart ranks the equipped cards satisfy: fusionframework::perksystem answers the player's HasPerk
// conditions and Papyrus Actor.HasPerk from Satisfies while the fo76 system is active.
bool Satisfies(const RE::BGSPerk& perk);
void Set(std::vector<const RE::BGSPerk*> perks);
void Clear();
}
