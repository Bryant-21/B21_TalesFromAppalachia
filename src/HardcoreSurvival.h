#pragma once

#include <cstdint>

namespace F4SE { class SerializationInterface; }

// FO4 Survival integration without overriding Hardcore:HC_ManagerScript: after vanilla processes a consumable or a
// sustenance tick, Tales corrects the script's state for the Survival Syringe, Carnivore/Herbivore meals, Speed Demon
// and CAMP perk drain, the playable ghoul and Vaccinated.
namespace b21tfa::hardcore {
inline constexpr std::uint32_t kSaveTag = 0x43484654;  // 'TFHC'
void Install();
void BeforeLoad();
void OnGameLoaded();
void Revert();
void Save(const F4SE::SerializationInterface* serial);
bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length);
}
