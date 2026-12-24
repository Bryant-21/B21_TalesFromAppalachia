#pragma once

namespace RE { class TESObjectREFR; }
namespace b21tfa::bullion {
// The actor vendors that sell for bullion, Stamps or badges (machines open on activation instead).
bool TradesAt(RE::TESObjectREFR& reference);
bool OpenTrade(RE::TESObjectREFR& reference);
bool Install();
void Close();
void RewardScoutBadges();
}
