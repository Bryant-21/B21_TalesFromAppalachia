#pragma once
#include <cstdint>
#include <string_view>
namespace RE { class Actor; class PlayerCharacter; }
namespace F4SE { class SerializationInterface; }
namespace b21tfa::perksupport {
inline constexpr std::uint32_t kSaveTag = 0x52504654;
void Install();
void BeforeLoad();
void OnGameLoaded();
void Update(RE::PlayerCharacter* player, float delta);
void OnRevived(RE::Actor* target, RE::Actor* reviver);
bool SupportsCard(std::string_view key);
float OutgoingDamageMultiplier(RE::Actor* attacker);
void Revert();
void Save(const F4SE::SerializationInterface* serial);
bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type,
    std::uint32_t version, std::uint32_t length);
}
