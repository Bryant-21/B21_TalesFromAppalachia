#pragma once

#include <optional>

// FO76 adventure-mode hunger/thirst outside FO4 Survival: needs drain, food and drink fill them,
// full needs grant FO76's buffs, empty needs cost nothing. Survival keeps HC_ManagerScript.
namespace b21tfa::sustenance {
struct Fractions { float hunger{}, thirst{}; };
// Fed/hydrated fractions (1 = full) while Tales drives needs; nullopt in Survival or as a ghoul.
std::optional<Fractions> Current();
// Adds FO76 hunger/thirst deficit (Parasites' food loss, Dysentery's water loss). False when Tales
// is not driving needs (Survival, ghoul, not loaded).
bool Worsen(float hunger, float thirst);
bool RegisterPapyrus();
bool IsInstalled();
void Install();
void BeforeLoad();
void OnGameLoaded();
}
