#pragma once

#include "LeveledListSubject.h"
#include "fusionframework/Rolls.h"

namespace F4SE { class SerializationInterface; }

namespace b21tfa::leveled {

// The subject stack lives in FusionFramework.dll, so pushes from other B21 mods reach these rolls.
using Subject = fusionframework::rolls::Subject;
using ScopedSubject = fusionframework::rolls::Scoped;

// kGameDataReady. Hooks FO4's leveled roll; false leaves every list to FO4.
bool Install();

struct Catalog;

// The loaded catalog, or null when none loaded. Read-only after kGameDataReady.
const Catalog* LoadedCatalog();

// A roll of this LVLN/LVLI can come out differently inside a live nuke zone (849 on a nuke region).
bool ReachesNukeZone(RE::TESForm* list);
// Tales disabled the ref because its own 0x08 template roll came back empty (TFAD).
bool DisabledForEmptyRoll(const RE::TESObjectREFR* ref);

// TFAD co-save: refs Tales disabled because their 0x08 template roll came back empty.
void Save(const F4SE::SerializationInterface* serial);
bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length);
void Revert();

}
