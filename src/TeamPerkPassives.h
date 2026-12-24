#pragma once
#include <cstdint>
#include <string_view>
namespace RE { class PlayerCharacter; }
namespace F4SE { class SerializationInterface; }
namespace b21tfa::teamperks {
inline constexpr std::uint32_t kSaveTag = 0x50544654;
void Install();
bool SupportsCard(std::string_view key);
void BeforeLoad();
void OnGameLoaded();
void Update(RE::PlayerCharacter* player, float delta);
float IncomingDamageMultiplier();
bool HasActiveBonus();
void Revert();
void Save(const F4SE::SerializationInterface* serial);
bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length);
}
