#pragma once

#include <nlohmann/json_fwd.hpp>

namespace F4SE { class SerializationInterface; }
namespace b21tfa::ghoul {
inline constexpr unsigned kSaveTag = 0x4C484754;
struct Snapshot { bool active{}; float feral{-1}, glow{}; };
Snapshot Current();
struct ResourceSnapshot { bool active{}; float feral{}, glow{}, maximumGlow{}; };
ResourceSnapshot Resources();
bool SpendGlow(float amount);
bool GainGlow(float amount);
bool ReduceFeral(float amount);
bool Available();
// The PlayerGhoul documents of every active plugin merged (later wins) into one catalog: settings at the top level plus
// cards (key source), chems (key form) and appearance (key source). Parsed once; empty when no document exists.
const nlohmann::json& CatalogJson();
bool HitHookReady();
bool IsGhoul();
// 0 original, 1 weathered, 2 smooth, -1 next eye color. Applied when the player is free.
void SelectAppearance(int style);
void RequestReverse();
void Install();
void BeforeLoad();
void OnGameLoaded();
void Revert();
bool RegisterPapyrus();
void Save(const F4SE::SerializationInterface* serial);
bool LoadRecord(const F4SE::SerializationInterface* serial, unsigned type, unsigned version, unsigned length);
}
