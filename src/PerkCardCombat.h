#pragma once

#include <optional>
#include <string_view>
#include <span>
#include <cstdint>

namespace RE { class Actor; class HitData; }

namespace b21tfa::perkcombat {
bool Install();
void BeforeLoad();
void OnGameLoaded();
// FO76 engine values FO4 lacks: health fraction, kill streak, Onslaught and Bullet Storm stacks.
std::optional<float> EngineValue(RE::Actor& actor, std::uint32_t id);
void Update(float gameplaySeconds, bool gameplayActive);
void OnHit(RE::Actor* target, RE::HitData* hit, float ghoulBonus = 0);
bool Supports(std::string_view card);
bool OwnsEffects(std::string_view card);
bool InstallEnergyBonus(std::string_view card, std::span<const std::uint32_t> rankPerks, float (*bonus)());
bool InstallLimbBonus(std::string_view card, std::span<const std::uint32_t> rankPerks, float (*bonus)());
}
