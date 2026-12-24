#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace b21tfa::pipboytabs::core {
struct CurrencyBalance {
    const char* name;
    std::uint32_t amount;
    std::uint32_t max;
};

struct CollectionRow {
    std::string name;
    std::uint32_t amount;
    std::uint32_t max;
};

inline std::vector<CollectionRow> BuildCollectionRows(const std::vector<CurrencyBalance>& balances)
{
    std::vector<CollectionRow> rows;
    for (const auto& balance : balances) {
        if (!balance.name || !*balance.name) continue;
        rows.push_back({balance.name, balance.amount, balance.max});
    }
    return rows;
}
}
