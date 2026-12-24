#pragma once

#include <RE/Fallout.h>
#include <string_view>

namespace F4SE { class SerializationInterface; }

namespace b21tfa::perkprocs {
inline constexpr unsigned kSaveTag = 0x51504654;
bool Install();
void BeforeLoad();
void OnGameLoaded();
void Update(float gameplaySeconds, bool gameplayActive);
void OnHit(RE::Actor* target, RE::HitData* hit);
void OnActorReset(RE::Actor* actor);
void OnWeaponFired(std::uint64_t token,
    const RE::BSTArray<RE::NiPointer<RE::Projectile>, RE::BSScrapArrayAllocator>& projectiles);
bool SupportsCard(std::string_view card);
float DeflectChanceBonus(const RE::Actor* actor);
void Revert();
void Save(const F4SE::SerializationInterface* serial);
bool LoadRecord(const F4SE::SerializationInterface* serial, unsigned type, unsigned version, unsigned length);
}
