#pragma once

#include "CombatPerkStacksState.h"

#include <RE/Fallout.h>
#include <optional>

namespace b21tfa::combatperks {

using EquippedCardsProvider = std::optional<EquippedCards> (*)();

void SetEquippedCardsProvider(EquippedCardsProvider provider);
bool Install();
void BeforeLoad();
void OnGameLoaded();
void Revert();
void OnPlayerDeath();
void Update(float gameplaySeconds, bool gameplayActive);
void AdvanceHUD(float seconds);

AttackReceipt OnPlayerWeaponFired(std::uint64_t token,
    const RE::BSTArray<RE::NiPointer<RE::Projectile>, RE::BSScrapArrayAllocator>& projectiles);
void OnPlayerDirectHit(std::uint64_t token);
void OnPlayerKill();
void OnPlayerReload();
void OnPlayerWeaponChanged();

Modifiers AttackModifiers(std::uint64_t token, const AttackContext& attack);
float ApplyDamage(float damage, std::uint64_t token, const AttackContext& attack);
void ApplyHitDamage(RE::HitData& hit, const AttackContext& attack);
float ReloadSpeedBonus();
std::pair<std::uint8_t, std::uint8_t> CurrentStacks();
bool Available();
bool SupportsCard(std::string_view key);

}
