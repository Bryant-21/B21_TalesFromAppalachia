#pragma once
#include <nlohmann/json.hpp>

#include <optional>
#include <span>
#include <vector>

// Equipment condition lives in B21_CND (fusionframework/contracts/B21CND.h). Tales registers its FO76 extras
// there (perk card ranks, legendary stars and vendor effects, combat perk listeners) and asks it the few things its
// own features need; all of that is a no-op without B21_CND. The FO76 repair kits go into FusionFramework's shared
// list instead, for any condition mod.
namespace b21tfa::cnd {

// kGameDataReady, after perk cards, legendary stars and combat perks installed. Lists the FO76 repair kits even without B21_CND.
void Register();

// Condition is on in B21_CND.
bool Enabled();
// B21_CND's shot/hit events (and so the combat perk listeners) are running.
bool EventsReady();
bool SupportsPerkEntry(const RE::BGSPerk& perk, unsigned point, unsigned count);
std::optional<float> CraftedMaximum(RE::TESBoundObject* object, const RE::ExtraDataList* extra);
bool SpecialtyVendor(std::span<RE::TESFaction* const> factions);

// Version-1 Condition documents with a verified mapping (Data/F4SE/Plugins/B21_CND/Condition), in load order.
// Parsed once; empty without them.
const std::vector<nlohmann::json>& ConditionDocuments();

}
