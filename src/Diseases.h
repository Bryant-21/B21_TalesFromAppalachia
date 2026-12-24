#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace RE { class PlayerCharacter; }
namespace F4SE { class SerializationInterface; }

// FO76 disease catching and cures outside FO4 Survival, driven by the BACUP
// Diseases.json export: eating/drinking, dirty and toxic water, toxic air, disease traps, sleeping
// in dirty beds and hits from "Diseased" creatures; FO76 cure items, Antibiotic and addiction cures.
namespace b21tfa::diseases {
inline constexpr std::uint32_t kSaveTag = 'TDIS';
void Install();
void BeforeLoad();
void OnGameLoaded();
void Save(const F4SE::SerializationInterface*);
bool LoadRecord(const F4SE::SerializationInterface*, std::uint32_t type, std::uint32_t version, std::uint32_t length);
void Revert();

// In toxic air or risky water without protective gear ([Gameplay] bDiseaseRiskWarnings). Any thread.
bool AtRisk();
struct Status {
    std::string name;
    double remaining{};  // seconds; 0 when untimed
};
// The diseases the player carries, refreshed every second ([Gameplay] bDiseasePipboyTimers). Any thread.
std::vector<Status> Timers();
unsigned AddictionCount(RE::PlayerCharacter& player);
}
