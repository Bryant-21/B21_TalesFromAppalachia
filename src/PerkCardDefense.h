#pragma once

#include <string_view>
#include <cstdint>
#include <span>

namespace RE { class Actor; class HitData; class PlayerCharacter; }

namespace b21tfa::perkdefense {
void Install();
void BeforeLoad();
void OnGameLoaded();
void Update(RE::PlayerCharacter* player, float gameplaySeconds);
void OnHit(RE::Actor* target, RE::HitData* hit);
bool InstallEyeHunter(std::span<const std::uint32_t> rankPerks, float (*bonus)());
bool InstallConcentratedFire(std::span<const std::uint32_t> rankPerks, float (*bonus)());
void OnRealtimeVATSMiss(float reward);
bool SupportsCard(std::string_view card);
bool DeflectReady();
float DiseaseRiskMultiplier();
// Vaccinated's SURV_DiseaseResistance bonus, which FO76 adds to the player's other disease resistance.
float DiseaseResistanceBonus();
}
