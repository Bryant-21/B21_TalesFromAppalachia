#pragma once
#include <cstdint>
#include <map>
#include <span>

namespace b21tfa::scraptostash {
struct Component {
    std::uint32_t scrapItem{};
    std::int32_t  perUnit{};
};

using Yield = std::map<std::uint32_t, std::int64_t>;

inline void AddYield(Yield& yield, std::int64_t count, std::span<const Component> components)
{
    if (count <= 0) return;
    for (const auto& component : components)
        if (component.scrapItem && component.perUnit > 0) yield[component.scrapItem] += count * component.perUnit;
}
}
