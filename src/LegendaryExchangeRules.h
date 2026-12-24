#pragma once

#include <array>

namespace b21tfa::exchange {

enum class ItemKind { Weapon, Armor, PowerArmor };

struct Prices {
    std::array<int, 5> weapon{ 5, 15, 40, 52, 58 };
    std::array<int, 5> armor{ 3, 9, 24, 31, 34 };
    std::array<int, 5> powerArmor{ 10, 20, 45, 57, 63 };

    int Get(ItemKind kind, int stars) const
    {
        if (stars < 1 || stars > 5) return 0;
        const auto& values = kind == ItemKind::Weapon ? weapon :
                             kind == ItemKind::PowerArmor ? powerArmor : armor;
        return values[stars - 1];
    }
};

}
