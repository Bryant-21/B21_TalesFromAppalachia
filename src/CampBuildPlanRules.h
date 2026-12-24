#pragma once

#include <span>

namespace b21tfa::campbuild {
struct PlanCondition {
    bool plan{}, passes{}, orNext{};
};

inline bool PlansSatisfied(std::span<const PlanCondition> conditions)
{
    bool group{}, result{true};
    for (const auto& condition : conditions) {
        group |= !condition.plan || condition.passes;
        if (!condition.orNext) {
            result &= group;
            group = false;
        }
    }
    return result && (conditions.empty() || !conditions.back().orNext || group);
}
}
