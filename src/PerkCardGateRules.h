#pragma once

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <string_view>

#include "PerkCardState.h"
#include "PerkCardVanillaGates.h"

namespace b21tfa::perkcards {

// Rounded up so any equipped family card unlocks at least FO4 rank 1.
inline unsigned GateRank(const VanillaGate& gate, const std::map<std::string, std::uint8_t>& cards, const Catalog& catalog)
{
    unsigned score{}, total{};
    for (auto card : gate.cards) {
        const auto entry = catalog.cards.find(std::string(card));
        if (card.empty() || entry == catalog.cards.end()) continue;
        total += static_cast<unsigned>(entry->second.ranks.size());
        if (const auto level = cards.find(std::string(card)); level != cards.end()) score += level->second;
    }
    const auto ranks = static_cast<unsigned>(std::ranges::count_if(gate.ranks, [](auto rank) { return !rank.empty(); }));
    return total ? (ranks * std::min(score, total) + total - 1) / total : 0;
}

inline std::set<std::string_view> SatisfiedGateRanks(const std::map<std::string, std::uint8_t>& cards, const Catalog& catalog,
    bool grantOnly)
{
    std::set<std::string_view> result;
    for (const auto& gate : kVanillaGates) {
        if (grantOnly && !gate.grant) continue;
        for (unsigned i = 0, n = GateRank(gate, cards, catalog); i < n; ++i) result.insert(gate.ranks[i]);
    }
    return result;
}
}
