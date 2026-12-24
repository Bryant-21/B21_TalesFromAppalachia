#pragma once

#include <optional>

// Converted FO76 enemies follow FO76's level curve tables for health, resistances, kill XP and
// damage, from BACUP's NpcStats catalog.
namespace b21tfa::npcstats {

bool Install();

// True when the base carries a catalog marker, i.e. its stats come from a converted FO76 NPC.
bool Covers(const RE::TESNPC* npc);

// The FO76 base health for an actor's base at its level, when its base is covered.
std::optional<float> BaseHealth(const RE::Actor& actor);

// FusionFramework's explosion listener (order 10, registered by Install) hands each new explosion here.
void OnExplosionSpawned(RE::Explosion* explosion, RE::BGSExplosion* base, RE::TESObjectREFR* owner);

}  // namespace b21tfa::npcstats
