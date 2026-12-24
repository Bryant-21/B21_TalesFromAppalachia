#pragma once

#include <cstdint>
#include <cstddef>
#include <cstring>
#include <vector>

namespace b21tfa::perkcrafting {

template<class Entries> std::size_t RemoveContractorEntryPoints(Entries& entries)
{
    std::vector<typename Entries::value_type> kept;
    for (auto* entry : entries) {
        bool remove{};
        if (entry) {
            std::uintptr_t* table;
            std::memcpy(&table,entry,sizeof(table));
            const auto type = reinterpret_cast<std::uint32_t(*)(const void*)>(table[4])(entry);
            if (type == 2) {
                std::uint8_t point;
                std::memcpy(&point,reinterpret_cast<const std::byte*>(entry)+0x10,sizeof(point));
                remove = point == 25;
            }
        }
        if (!remove) kept.push_back(entry);
    }
    const auto removed = entries.size() - kept.size();
    if (removed) {
        entries.clear();
        for (auto* entry : kept) entries.push_back(entry);
    }
    return removed;
}

}
