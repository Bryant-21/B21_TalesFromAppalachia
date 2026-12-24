#pragma once

#include <cstdint>
#include <string_view>

#include <RE/B/BSTArray.h>
#include <RE/N/NiPointer.h>

namespace RE { class Actor; class HitData; class PlayerCharacter; class Projectile; class Explosion; class TESObjectREFR; }
namespace F4SE { class SerializationInterface; }

namespace b21tfa::perkghoul {
inline constexpr std::uint32_t kSaveTag = 0x43474654;
bool Install();
bool SupportsCard(std::string_view key);
bool OwnsEffects(std::string_view key);
// The legendary Feral Rage card discounts the Glow costs evaluated here.
bool FeralRageReady();
void BeforeLoad();
void OnGameLoaded();
void Update(RE::PlayerCharacter* player, float delta);
float OnHit(RE::Actor* target, RE::HitData* hit);
void OnWeaponFired(std::uint64_t token, const RE::BSTArray<RE::NiPointer<RE::Projectile>, RE::BSScrapArrayAllocator>& projectiles);
void OnExplosionSpawned(RE::Explosion* explosion, RE::TESObjectREFR* source);
float InstantReloadChance();
float TypedEnergyBonus();
float LimbBonus();
float AccuracyBonus();
float EnvironmentalRadiationMultiplier();
void Revert();
void Save(const F4SE::SerializationInterface* serial);
bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type,
    std::uint32_t version, std::uint32_t length);
}
