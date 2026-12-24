#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>

namespace b21tfa::bullion {
constexpr std::uint32_t kBullionLimit = 10000;
constexpr std::uint32_t kBullionPerNote = 10;

constexpr std::uint32_t Exchangeable(std::uint32_t notes, std::uint32_t bullion)
{
    return std::min(notes, (kBullionLimit - std::min(bullion, kBullionLimit)) / kBullionPerNote);
}

constexpr std::uint32_t Price(std::uint32_t value, bool minerva)
{
    return minerva ? static_cast<std::uint32_t>((std::uint64_t(value) * 3 + 2) / 4) : value;
}

// Both inventory deltas are checked; a rejected delivery returns the payment.
template<class Inventory, class Item>
bool ExchangeItems(Inventory& inventory, Item payment, std::uint32_t cost,
                   Item reward, std::uint32_t amount)
{
    const auto paidBefore = inventory.Count(payment);
    const auto rewardBefore = inventory.Count(reward);
    if (!cost || !amount || payment == reward || paidBefore < cost ||
        cost > INT32_MAX || amount > INT32_MAX || rewardBefore > INT32_MAX - amount) return false;
    inventory.Remove(payment, cost);
    const auto paidAfter = inventory.Count(payment);
    if (paidAfter != paidBefore - cost) {
        if (paidAfter < paidBefore) inventory.Add(payment, paidBefore - paidAfter);
        return false;
    }
    inventory.Add(reward, amount);
    const auto rewardAfter = inventory.Count(reward);
    if (rewardAfter == rewardBefore + amount) return true;
    if (rewardAfter > rewardBefore) inventory.Remove(reward, rewardAfter - rewardBefore);
    inventory.Add(payment, cost);
    return false;
}

template<class Inventory, class Stock, class Item>
bool PurchaseItem(Inventory& inventory, Stock& stock, Item payment, std::uint32_t cost, Item item)
{
    const auto balance = inventory.Count(payment);
    const auto owned = inventory.Count(item);
    const auto available = stock.Count(item);
    if (!cost || cost > INT32_MAX || balance < cost || owned >= INT32_MAX || !available || payment == item) return false;
    inventory.Remove(payment, cost);
    const auto paid = inventory.Count(payment);
    if (paid != balance - cost) {
        if (paid < balance) inventory.Add(payment, balance - paid);
        return false;
    }
    stock.Deliver(item);
    const auto delivered = inventory.Count(item);
    const auto remaining = stock.Count(item);
    if (delivered == owned + 1 && remaining == available - 1) return true;
    if (delivered > owned) inventory.Remove(item, delivered - owned);
    if (remaining < available) stock.Add(item, available - remaining);
    inventory.Add(payment, cost);
    return false;
}
}
