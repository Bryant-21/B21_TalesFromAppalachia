#pragma once
#include "ScrapToStashRules.h"
#include <vector>

namespace RE { class TESBoundObject; class TESForm; class TESObjectMISC; class TESObjectREFR; }

namespace b21tfa::scraptostash {
void Install();
// The player used an aid item; the scrap kit sends their junk to the stash.
void Consumed(const RE::TESForm* item);
// Null until the SeventySix conversion carries the FO76 item as a usable aid item.
RE::TESBoundObject* Item();
std::vector<Component> JunkComponents(RE::TESObjectMISC&);
std::int64_t ScrapJunkTo(RE::TESObjectREFR& destination);
}
