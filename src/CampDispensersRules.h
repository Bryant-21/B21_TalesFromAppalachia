#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>

// C.A.M.P. dispensers (kegs, punch bowls, candy bowls, the gift tree and the Nuka-Cola vending
// machine). The converted FO4 activator keeps neither its allowed item types nor its maximum
// stock, so both live here. The owner stocks a dispenser and visitors take from it; offline the
// player is both, so one activation takes a unit while stock lasts and restocks when it is empty.
namespace b21tfa::campdispensers {
inline constexpr std::uint32_t kPlayerDispenserKeyword = 0x3F51E4;
inline constexpr std::uint32_t kDefaultMaxStock = 20;

enum class Group : std::uint8_t { Alcohol, Soda, Candy, Gift };
enum class Action : std::uint8_t { Nothing, Take, Stock };

struct Dispenser { std::uint32_t base; Group group; std::uint32_t maxStock; };

// SeventySix.esm local ids.
inline constexpr std::array kDispensers{
    Dispenser{0x3FBC47, Group::Alcohol, 20},  // Workshop_BeerKeg
    Dispenser{0x3FBC46, Group::Alcohol, 40},  // ATX_Workshop_PunchBowl
    Dispenser{0x7A1050, Group::Alcohol, 40},  // DE2024_Halloween_Workshop_BloodBowl
    Dispenser{0x42716B, Group::Alcohol, 20},  // ATX_Workshop_BeerKeg_Nukashine_01
    Dispenser{0x424740, Group::Alcohol, 20},  // ..._02
    Dispenser{0x42716C, Group::Alcohol, 20},  // ..._03
    Dispenser{0x42716D, Group::Alcohol, 20},  // ..._04
    Dispenser{0x795772, Group::Alcohol, 20},  // SCORE_S18_Workshop_BlueRidgeBeerKeg01
    Dispenser{0x795289, Group::Alcohol, 20},  // ..02
    Dispenser{0x795773, Group::Alcohol, 20},  // ..03
    Dispenser{0x795774, Group::Alcohol, 20},  // ..04
    Dispenser{0x56FB74, Group::Soda, 15},     // ATX_NukaColaVendingMachine_01
    Dispenser{0x578649, Group::Candy, 10},    // ATX_Workshop_HalloweenCandyBowl
    Dispenser{0x59CA4B, Group::Gift, 10},     // zzzFestive_Workshop_HolidayGiftTree
};

// Item-type keywords each group accepts (SeventySix.esm): MixedDrinkAlcoholType, SpiritAlcoholType,
// WineAlcoholType, BeerAlcoholType, DrinkTypeSoda, ObjectTypeCandy, Festive_HolidayGiftType.
inline constexpr std::array<std::uint32_t, 4> kAlcoholKeywords{0x3FBC4B, 0x3FBC4A, 0x3FBC49, 0x3FBC48};
inline constexpr std::array<std::uint32_t, 5> kSodaKeywords{0x3FBC4A, 0x3FBC49, 0x3FBC48, 0x13484B, 0x3FBC4B};
inline constexpr std::array<std::uint32_t, 1> kCandyKeywords{0x44D49C};
inline constexpr std::array<std::uint32_t, 1> kGiftKeywords{0x59CA50};

inline std::span<const std::uint32_t> KeywordsFor(Group group)
{
    switch (group) {
    case Group::Alcohol: return kAlcoholKeywords;
    case Group::Soda: return kSodaKeywords;
    case Group::Candy: return kCandyKeywords;
    case Group::Gift: return kGiftKeywords;
    }
    return {};
}

inline std::optional<Dispenser> FindDispenser(std::uint32_t localBase)
{
    for (const auto& dispenser : kDispensers)
        if (dispenser.base == localBase) return dispenser;
    return std::nullopt;
}

struct Stack { std::uint32_t item{}; std::uint32_t count{}; };

inline Action Decide(std::uint32_t stocked, std::span<const Stack> carried)
{
    if (stocked > 0) return Action::Take;
    return std::ranges::any_of(carried, [](const Stack& s) { return s.item && s.count; }) ? Action::Stock : Action::Nothing;
}

// The largest carried stack goes in, up to the dispenser's capacity. Ties keep the earlier stack.
inline std::optional<Stack> PickStock(std::span<const Stack> carried, std::uint32_t capacity)
{
    const Stack* best = nullptr;
    for (const auto& stack : carried)
        if (stack.item && stack.count && (!best || stack.count > best->count)) best = &stack;
    if (!best || !capacity) return std::nullopt;
    return Stack{best->item, std::min(best->count, capacity)};
}
}
