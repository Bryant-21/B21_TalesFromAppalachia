#pragma once
#include <cstdint>
#include <utility>
#include <vector>

namespace b21tfa::legendarycrafting {
    // effect FormID -> pool item FormID
    using LooseModPair = std::pair<std::uint32_t, std::uint32_t>;

    struct LooseModAssignment {
        std::vector<LooseModPair> pairs;
        std::size_t               unassigned{};
    };

    // Gives every effect one pool item. A save's pairs win when both sides are still valid, so an
    // item already in the player's inventory keeps meaning the same effect; the remaining effects
    // take the free items in pool order.
    LooseModAssignment AssignLooseMods(const std::vector<std::uint32_t>& effects,
                                       const std::vector<std::uint32_t>& pool,
                                       const std::vector<LooseModPair>&  saved);
}
