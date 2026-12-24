#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "PipboyTabs76/core/CollectionsRows.h"

namespace RE { class TESBoundObject; }

// Tales' currencies (scrip, bullion, stamps, treasury notes, badges, perk coins, perk packs) reported to Fusion HUD's
// currency popup (FUSIONHUD_Api::currencyChange) with their sounds. Fusion HUD watches caps itself.
namespace b21tfa::currency {
void Install();
void BeforeLoad();
void OnGameLoaded();
void PerkCoinsChanged(std::uint32_t before, std::uint32_t after);
void PerkPacksAdded(std::uint32_t count, std::uint32_t total);
std::vector<pipboytabs::core::CurrencyBalance> Snapshot();
bool IsCurrency(const RE::TESBoundObject* object);
// The currency's fusionui icon key ("currency.caps", "currency.scrip", ...), empty for any other object.
std::string IconKey(const RE::TESBoundObject* object);
}
