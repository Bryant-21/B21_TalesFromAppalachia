#pragma once

#include <cstdint>
#include <array>
#include <string_view>

namespace b21tfa::legendary {
// Lock-free: callers may hold their own feature locks.
std::uint8_t AppliedRank(std::string_view key);
bool Register();
void Install();
void OnGameLoaded();
void BeforeLoad();
void RefreshGhoulEligibility();
bool Available();
// L / held L3 on the stock perk chart, Fusion HUD's chart hint on its own (HudProvider/PipboyHud.cpp).
void OpenFromPerkChart(const char* via);
std::uint32_t PerkCoins();
bool CreditPerkCoins(std::uint32_t count);
std::array<std::uint8_t, 7> SpecialBonuses();
}
