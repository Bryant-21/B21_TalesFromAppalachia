#pragma once

#include "PerkCardCombatRules.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace RE { class MagicItem; class PlayerCharacter; }
namespace F4SE { class SerializationInterface; }

namespace b21tfa::itemeffects {
inline constexpr std::uint32_t kSaveTag = 'TIFX';

void Install();
void BeforeLoad();
void OnGameLoaded();
void Update(RE::PlayerCharacter& player, float seconds);
void Revert();
void Save(const F4SE::SerializationInterface* serial);
bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length);

// STAT_* bonuses of the player's equipment as of the last frame. Any thread.
std::shared_ptr<const perkcombat::Stats> Stats();
float Stat(std::string_view name);
// Perk card ranks granted by mods on worn equipment. Any thread.
std::map<std::string, std::uint8_t> WornCardRanks();

struct Description { float current{}, maximum{}; };
// What effect `index` of `item` is worth to the player now; nullopt when the engine's own magnitude is right.
std::optional<Description> Describe(const RE::MagicItem& item, unsigned index);
}
