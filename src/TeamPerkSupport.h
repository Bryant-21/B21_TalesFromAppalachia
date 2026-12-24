#pragma once
#include <string_view>
namespace RE { class Actor; class PlayerCharacter; class AlchemyItem; class HitData; }
namespace F4SE { class SerializationInterface; }
namespace b21tfa::teamsupport {
inline constexpr unsigned kSaveTag = 0x53544654;  // "TFTS"
void Install();
bool SupportsCard(std::string_view key);
void BeforeLoad();
void OnGameLoaded();
void Revert();
void Update(RE::PlayerCharacter* player, float delta);
bool OnHit(RE::Actor* target, const RE::HitData* hit);
void Consumed(RE::AlchemyItem* item);
float EMTCooldown();
void Save(const F4SE::SerializationInterface* serial);
bool LoadRecord(const F4SE::SerializationInterface* serial, unsigned type, unsigned version, unsigned length);
// Older versions saved these timers under Mysterious Savior's tag, which reads them and hands them on.
// False when the record is not a team support record.
bool LoadLegacyRecord(const F4SE::SerializationInterface* serial, unsigned version, std::string_view bytes);
}
