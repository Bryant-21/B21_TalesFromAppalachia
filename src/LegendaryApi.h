#pragma once
#include <cstdint>

#include "fusionframework/Api.h"
#include "fusionframework/contracts/B21Legendary.h"

// Tales' side of B21_Legendary (contracts/B21Legendary.h). Without B21_Legendary every call answers "no stars".
namespace b21tfa::legendaryapi {
// Null until B21_Legendary has published its table.
const B21Legendary_Api* Api();
bool Ready();
int ItemStars(const RE::TESBoundObject* object, const RE::ExtraDataList* extra);
int StarSlot(const RE::BGSMod::Attachment::Mod* mod);
bool AttachCandidate(RE::TESObjectREFR* item, unsigned stars);
bool GenerateItem(RE::TESObjectREFR* container, int stars);
bool ForceRank(RE::Actor* actor, int rank);
unsigned RecentPenalty(std::uint32_t baseFormID);
void RecordGranted(std::uint32_t baseFormID);
// Tales' bounty-boss marker (FFD820).
RE::ActorValueInfo* BountyBossValue();

// Papyrus natives B21_TFA_LegendaryStarsNative (at plugin load).
bool Register();
// Tales' provider, the unique-name decorator and the crafting add-ons (kGameDataReady).
void Install();
void OnMessage(std::uint32_t type, void* data);
}
