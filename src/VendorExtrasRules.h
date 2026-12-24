#pragma once
#include <algorithm>
#include <cstdint>

namespace b21tfa::vendorextras {
inline std::int32_t LegendaryModValue(std::int32_t normal, int tier)
{
    return tier >= 1 && tier <= 5 ? std::max(normal, 1000 * tier) : normal;
}
}
