#pragma once
#include <string_view>

namespace RE { class TESBoundObject; class BGSInventoryItem; }

namespace b21tfa::perkweights {
void Install();
void BeforeLoad();
void OnGameLoaded();
void Refresh();
bool SupportsCard(std::string_view card);
float AdjustDisplayWeight(const RE::BGSInventoryItem& item, unsigned stackIndex, float weight);
}
