#pragma once
#include "LegendaryPerkAbilityRules.h"
#include <span>
namespace RE { class Actor; class HitData; class PlayerCharacter; }
namespace F4SE { class SerializationInterface; }
namespace b21tfa::legendary::abilities {
inline constexpr std::uint32_t kSaveTag = 0x42414654;
void Install();
void SetHitHookReady(bool ready);
bool Ready(std::string_view key);
void SetRanks(std::span<const std::uint8_t> ranks);
void Update(RE::PlayerCharacter* player, float delta);
void OnHit(RE::Actor* target, RE::HitData* hit);
bool InterceptPlayerDeath(RE::PlayerCharacter* player);
Cooldown PowerArmorRebootCooldown();
void BeforeLoad();
void OnGameLoaded();
void Revert();
void Save(const F4SE::SerializationInterface* serial);
bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length);
}
