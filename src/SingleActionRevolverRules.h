#pragma once
#include <algorithm>
#include <cstdint>
#include <string_view>

namespace b21tfa::singleaction {
enum class Cycle { Ready, Fired, Hammer, Reload };

constexpr bool BlocksAttack(bool singleAction, Cycle cycle)
{
    return singleAction && (cycle == Cycle::Fired || cycle == Cycle::Hammer);
}

constexpr bool RequestsHammer(bool singleAction, Cycle cycle, std::string_view event)
{
    return singleAction && cycle == Cycle::Fired && event == "weaponFire";
}

constexpr std::uint16_t ShellCapacity(std::uint32_t loaded, std::uint16_t capacity)
{
    return static_cast<std::uint16_t>(std::min(loaded + 1, static_cast<std::uint32_t>(capacity)));
}

constexpr bool ContinueReload(std::uint32_t before, std::uint32_t loaded,
    std::uint16_t capacity, std::uint32_t totalAmmo)
{
    return loaded > before && loaded < capacity && totalAmmo > loaded;
}
}
