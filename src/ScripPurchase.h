#pragma once

#include <cstdint>
#include <climits>

namespace b21tfa::exchange {
template<class Inventory, class Item, class Deliver>
bool PayScrip(Inventory& inventory, Item currency, Item item, std::uint32_t price, Deliver deliver)
{
    const auto balance = inventory.Count(currency);
    const auto before = inventory.Count(item);
    if (!price || price > INT32_MAX || balance < price || before >= INT32_MAX || item == currency) return false;
    inventory.Remove(currency, price);
    const auto paid = inventory.Count(currency);
    if (paid != balance - price) {
        if (paid < balance) inventory.Add(currency, balance - paid);
        return false;
    }
    deliver();
    if (inventory.Count(item) == before + 1) return true;
    inventory.Add(currency, price);
    return false;
}
}
