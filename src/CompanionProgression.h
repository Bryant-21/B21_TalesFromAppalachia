#pragma once

#include <cstdint>
#include <nlohmann/json.hpp>

namespace F4SE { class SerializationInterface; }

namespace b21tfa::companionprogression {
inline constexpr std::uint32_t kSaveTag = 0x50434654;
void BeforeLoad();
void OnGameLoaded();
void Revert();
void Refresh();
void AwardExperience(float amount);
bool Enabled();
unsigned ActorLevel(std::uint32_t actor);
struct HUDState {
    unsigned level{};
    float levelUp{-1};
};
HUDState HUDProgress(std::uint32_t actor);
nlohmann::json Snapshot();
void Save(const F4SE::SerializationInterface* serial);
bool LoadRecord(const F4SE::SerializationInterface* serial, unsigned type, unsigned version, unsigned length);
}
