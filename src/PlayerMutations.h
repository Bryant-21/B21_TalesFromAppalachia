#pragma once

#include <functional>
#include <string_view>

namespace F4SE { class SerializationInterface; }
namespace RE { class TESForm; class Actor; class MagicItem; }
namespace b21tfa::playermutations {
inline constexpr unsigned kSaveTag = 0x4D414654;
bool RegisterPapyrus();
bool IsCompanion(unsigned formID);
bool SupportsCard(std::string_view key);
void CureOneDisease();
void CureOneDisease(RE::Actor* actor);
// Ends every active disease; returns how many were found.
unsigned CureAllDiseases(RE::Actor* actor);
// Ends the active diseases whose spell `cure` accepts; returns how many.
unsigned CureDiseasesWhere(RE::Actor* actor, const std::function<bool(const RE::MagicItem&)>& cure);
// Carnivore/Herbivore food scale and Speed Demon sustenance scale; 1 when mutations are unavailable.
float FoodMultiplierFor(RE::TESForm* item);
// Carnivore/Herbivore: the matching food cannot cause disease.
bool FoodDiseaseImmuneFor(RE::TESForm* item);
float SustenanceMultiplier(float elapsedGameDays);
void Install();
void BeforeLoad();
void OnGameLoaded();
void Save(const F4SE::SerializationInterface* serial);
bool LoadRecord(const F4SE::SerializationInterface* serial, unsigned type, unsigned version, unsigned length);
void Revert();
}
