#include "LegendaryCrafting/LooseModAssignment.h"
#include <unordered_map>
#include <unordered_set>

namespace b21tfa::legendarycrafting {
    LooseModAssignment AssignLooseMods(const std::vector<std::uint32_t>& effects,
                                       const std::vector<std::uint32_t>& pool,
                                       const std::vector<LooseModPair>&  saved) {
        const std::unordered_set<std::uint32_t> wanted(effects.begin(), effects.end());
        const std::unordered_set<std::uint32_t> items(pool.begin(), pool.end());
        std::unordered_map<std::uint32_t, std::uint32_t> itemOf;
        std::unordered_set<std::uint32_t>                taken;
        for (const auto& [effect, item] : saved) {
            if (wanted.contains(effect) && items.contains(item) && !itemOf.contains(effect) && !taken.contains(item)) {
                itemOf.emplace(effect, item);
                taken.insert(item);
            }
        }

        LooseModAssignment result;
        auto               next = pool.begin();
        for (const auto effect : effects) {
            if (!itemOf.contains(effect)) {
                while (next != pool.end() && taken.contains(*next)) ++next;
                if (next == pool.end()) {
                    ++result.unassigned;
                    continue;
                }
                itemOf.emplace(effect, *next);
                taken.insert(*next);
            }
            result.pairs.emplace_back(effect, itemOf.at(effect));
        }
        return result;
    }
}
