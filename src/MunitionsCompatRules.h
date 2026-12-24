#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>

namespace b21tfa::munitions {
inline constexpr std::string_view kPlugin = "Munitions - An Ammo Expansion.esl";

struct AmmoPair {
    std::uint32_t munitions;
    std::uint32_t fo76;
    std::string_view name;
};

inline constexpr std::array kAmmoPairs{
    AmmoPair{0x0006CC, 0x00796E, ".50 Caliber Ball"},
    AmmoPair{0x0006DD, 0x01EC49, "Plasma Core"},
    AmmoPair{0x0007F0, 0x5A5DD2, "Arrow"},
    AmmoPair{0x0007F4, 0x32B235, "Crossbow Bolt"},
    AmmoPair{0x000FC7, 0x1CF27D, "40mm Grenade Round"},
};

template <class Ammo>
struct Replacement {
    Ammo* source{};
    Ammo* target{};
};

template <class Form, class Ammo, std::size_t N>
bool Replace(Form*& form, const std::array<Replacement<Ammo>, N>& replacements)
{
    if (!form) return false;
    for (const auto& pair : replacements) {
        if (form == pair.source && pair.target) {
            form = pair.target;
            return true;
        }
    }
    return false;
}

inline std::uint32_t RemovedCount(std::uint32_t before, std::uint32_t after, std::uint32_t requested)
{
    return after < before ? std::min(before - after, requested) : 0;
}
}
