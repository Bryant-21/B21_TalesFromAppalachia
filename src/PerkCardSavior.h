#pragma once
#include <cstdint>
#include <string_view>
namespace RE { class Actor; class PlayerCharacter; }
namespace F4SE { class SerializationInterface; }
namespace b21tfa::perksavior {
inline constexpr std::uint32_t kSaveTag = 0x53504654;
void Install();
bool SupportsCard(std::string_view key);
// A lethal hit rolled Mysterious Savior (card equipped, chance passed, not in a vault).
bool Rolls(RE::PlayerCharacter& player);
// Places the Savior beside the player; null when it cannot be placed.
RE::Actor* Spawn(RE::PlayerCharacter& player);
// Removes the placed Savior, if any.
void Dismiss();
void BeforeLoad();
void OnGameLoaded();
void Revert();
void Save(const F4SE::SerializationInterface* serial);
bool LoadRecord(const F4SE::SerializationInterface* serial, unsigned type, unsigned version, unsigned length);
}
