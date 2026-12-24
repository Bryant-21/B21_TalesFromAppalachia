#pragma once

#include "PerkCardMigration.h"

namespace b21tfa::perkcards {
struct PlayerSnapshot {
    VanillaSnapshot vanilla;
    Special training{};
    Special permanent{};
};

std::optional<PlayerSnapshot> ReadPlayerSnapshot();
void ResolveCardEffects(Catalog& catalog);
bool CaptureEffectBaseline(State& state, const Catalog& catalog);
bool ApplyPlayerState(const State& previous, State& next, const Catalog& catalog);
void CapturePermanentBonuses(State& state);
// Before the perk system's first refresh of a load: see ReleaseLegacyVanilla.
void MigrateLegacyVanilla(State& state);
}
