#pragma once
#include <string_view>
#include <cstdint>
namespace RE { class PlayerCharacter; class Actor; class HitData; class ActorValueInfo; class VATSCommand; }
namespace RE { class AlchemyItem; }
namespace F4SE { class SerializationInterface; }
namespace b21tfa::perkextras {
inline constexpr unsigned kSaveTag = 0x58504654;
void Install();
void BeforeLoad();
void OnGameLoaded();
void Update(RE::PlayerCharacter*, float seconds);
void OnHit(RE::Actor*, RE::HitData*);
float AddictionChance(RE::AlchemyItem*, float original);
void Consumed(RE::AlchemyItem*);
float Radiation(float amount);
float EvadeChance();
float DodgyAPCost();
float ModifyDrain(const RE::ActorValueInfo&, float amount);
float Stat(std::string_view);
float ConcentratedAccuracy();
void OnVATSShot(const RE::VATSCommand&);
void OnRealtimeVATSShot(std::uint32_t target, std::uint32_t limb);
bool SupportsCard(std::string_view);
bool OwnsEffects(std::string_view);
void Revert();
void Save(const F4SE::SerializationInterface*);
bool LoadRecord(const F4SE::SerializationInterface*, unsigned type, unsigned version, unsigned length);
}
