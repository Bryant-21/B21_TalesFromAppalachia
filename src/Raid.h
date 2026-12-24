#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace RE {
class Actor;
class HitData;
class PlayerCharacter;
}

// RD01 Gleaming Depths native support (B21:B21_TFA_RaidNative). Only B21_TFA_RaidController
// drives it; converted RD01 scripts expose state through stages, keywords and actor values.
namespace b21tfa::raid {
struct EncounterBar {
    std::uint32_t id;
    std::string name;
    float fraction;
    bool friendly;
};

bool RegisterPapyrus();
void Install();
void BeforeLoad();

// Integration points owned by other features (one call each).
// PlayerGhoul's Actor::DoHitMe detour, before the original: may rewrite damage fields in place.
void OnHitMe(RE::Actor* target, RE::HitData* hit);
enum class DeathHandling : std::uint8_t { None, Absorb, DeathScreen };
// Respawn's death chain, after death-preventing perks. Absorb: the raid recovered the player within
// the last 5 s (heal and return). DeathScreen: show the death screen, then RecoverAfterDeath.
DeathHandling ClassifyPlayerDeath(RE::PlayerCharacter& player);
// RESPAWN on a raid death: position at the current checkpoint and notify the raid controller.
// True once attempted (a refused move is logged, never retried into a second wipe); false when the
// raid is not running or has no checkpoint yet, so a loaded save can retry.
bool RecoverAfterDeath();
// FusionFramework's auto-calc health owner (Main.cpp): the solo-scaled base health for a raid actor, if any.
std::optional<float> HealthOverride(const RE::Actor* actor);
// StatusHUD::RefreshCombatMeters: up to three encounter rows while a raid encounter is active.
std::vector<EncounterBar> GetEncounterBars();
}
