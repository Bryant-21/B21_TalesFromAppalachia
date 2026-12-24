#pragma once
#include <cstdint>
#include <string_view>
namespace RE { class PlayerCharacter; }
namespace F4SE { class SerializationInterface; }
namespace b21tfa::perkutility {
inline constexpr std::uint32_t kSaveTag = 0x43554654;
void Install();
bool SupportsCard(std::string_view key);
bool OwnsEffects(std::string_view key);
bool InstantReloadReady();
float SustenanceMultiplier();
void BeforeLoad();
void OnGameLoaded();
void Refresh();
void Update(RE::PlayerCharacter* player, float delta);
void Revert();
void Save(const F4SE::SerializationInterface* serial);
bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type,
    std::uint32_t version, std::uint32_t length);
}
