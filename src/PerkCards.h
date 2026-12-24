#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>

#include <nlohmann/json_fwd.hpp>

namespace F4SE { class SerializationInterface; }

namespace b21tfa::perkcards {
// The merged PerkCards documents of the active plugins in the catalog shape the card readers parse
// (HEX:Plugin keys, {plugin, object_id, signature} bindings); null when none is installed. Parsed once,
// from kGameDataReady on. Every perk-card reader takes the catalog from here.
const nlohmann::json& CatalogJson();

void Install();
void BeforeLoad();
void OnGameLoaded();
void Revert();
void Save(const F4SE::SerializationInterface* serial);
bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type,
    std::uint32_t version, std::uint32_t length);

// Reward producers call on the game thread and clear their pending balance only
// after true. False leaves ownership with the producer for a later retry.
bool GrantPacks(std::uint64_t count);
bool Enabled();
bool Available();
bool Active();
std::uint32_t UnopenedPacks();
bool ShowMenu();
void RefreshSpecialBudget();
void RefreshCompanionShares();
void RefreshEquipmentRanks();
std::string SharedCompanionCard(std::uint32_t actor);
using CardRankMap = std::map<std::string, std::uint8_t>;
// Rebuilt only when the card state or the equipped-weapon bonus changes; per-frame callers use this one.
std::shared_ptr<const CardRankMap> EffectiveCardRanksShared();
std::map<std::string, std::uint8_t> EffectiveCardRanks();
bool RefreshGhoulEligibility();
unsigned GhoulChemDietRank();
bool GhoulMoralSupport();
unsigned GhoulHyperReflexesRank();
unsigned GhoulUnitedOrdealRank();
}
