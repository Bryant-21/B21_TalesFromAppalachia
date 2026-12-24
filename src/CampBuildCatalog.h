#pragma once

#include "CampBuildCatalogRules.h"

namespace b21tfa::campbuild {
// A form's plugin (lowercased) and local id; empty for runtime-created forms.
FormKey Identity(const RE::TESForm* form);
// The FO76 variant group (CampVariants) a recipe belongs to; nothing for a recipe without one.
std::optional<FormKey> VariantGroup(const RE::BGSConstructibleObject& recipe);
bool ModifyMode();
bool EditingObject();
// The ghost of `object`, the selected recipe's, shows red and won't place; nullptr clears the mark.
void MarkUnbuildable(const RE::TESForm* object);
bool InstallUnbuildableGhost();
// The workbench of the workshop session the player is in; null outside one.
void TrackWorkshop();
RE::TESObjectREFR* Workshop();
}
