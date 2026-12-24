#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

// FO76 C.A.M.P. furniture buffs: sitting in a matching piece for its use time casts its buff on the player. Pure.
namespace b21tfa::furniturebuffs {
struct Buff {
    std::uint32_t keyword;  // SeventySix.esm furniture type
    std::uint32_t spell;    // SeventySix.esm
    float seconds;
};

// The retired B21_TFA_FurnitureBuffController quest's three parallel arrays, in their order.
inline constexpr std::array<Buff, 16> kBuffs{{
    {0x3CD036, 0x3CD033, 30.0F},
    {0x3CD037, 0x05C528, 30.0F},
    {0x3CD038, 0x05C528, 30.0F},
    {0x50CD11, 0x50CD15, 30.0F},
    {0x5A4E2B, 0x3CD033, 30.0F},
    {0x5B359F, 0x5B519D, 15.0F},
    {0x5D98A6, 0x5D98A7, 1.0F},
    {0x5EDEE0, 0x5EDEE5, 15.0F},
    {0x644EA3, 0x644EA7, 15.0F},
    {0x65015B, 0x650155, 15.0F},
    {0x65015D, 0x650156, 15.0F},
    {0x65015A, 0x61F6AC, 15.0F},
    {0x65015C, 0x60497D, 15.0F},
    {0x76B52B, 0x76B52E, 15.0F},
    {0x897407, 0x897408, 30.0F},
    {0x89ADB2, 0x89ADB5, 15.0F},
}};

// The first buff whose keyword `has(index)` reports on the furniture.
template <class Has>
constexpr std::optional<std::size_t> Match(Has has)
{
    for (std::size_t i = 0; i < kBuffs.size(); ++i)
        if (has(i)) return i;
    return std::nullopt;
}

struct Pending {
    std::size_t buff;
    float remaining;
};

// Counts a pending buff down by one frame; true once its use time has passed.
constexpr bool Tick(Pending& pending, float delta)
{
    pending.remaining -= delta;
    return pending.remaining <= 0.0F;
}
}
