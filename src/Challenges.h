#pragma once

#include <cstdint>
#include <optional>

// Challenges are B21_Challenges' (fusionframework/contracts/B21Challenges.h; FO76's arrive as its
// Challenges/SeventySix.esm.json catalog). Tales registers perk card pack rewards and reads completion for the FO76
// leveled-list conditions. Without B21_Challenges every answer is unknown.
namespace b21tfa::challenges {
// kGameDataReady, after perkcards::Install.
void Install();
// Any thread; nullopt while B21_Challenges is busy, unloaded or missing.
std::optional<bool> IsCompleted(std::uint32_t id);
std::optional<bool> IsActive(std::uint32_t id);
}
