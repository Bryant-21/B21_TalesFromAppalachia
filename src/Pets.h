#pragma once

#include <cstdint>
#include <string>
#include <nlohmann/json.hpp>

namespace RE { class TESObjectREFR; }
namespace F4SE { class SerializationInterface; }

namespace b21tfa::pets {
inline constexpr unsigned kSaveTag = 0x54504654;
void Install();
void BeforeLoad();
void OnGameLoaded();
void Revert();
void Save(const F4SE::SerializationInterface* serial);
bool LoadRecord(const F4SE::SerializationInterface* serial, unsigned type, unsigned version, unsigned length);
bool CanPlace(RE::TESObjectREFR* reference);
bool HasActivePet();
unsigned ActiveLevel();
void AwardExperience(float amount, bool kill = false);
void OnFishCaught();
void OnGruntReward();
void OnInfestationReward();
nlohmann::json Snapshot();
void Request(std::string action, std::uint32_t home, std::string value = {});
void Preview(std::uint32_t home);
void ClosePreview();
}
