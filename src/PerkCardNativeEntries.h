#pragma once
#include <cstdint>
#include <cstring>
#include <vector>

namespace b21tfa::perkcards {
template<class Entries> std::size_t RemoveForeignEntryPoints(Entries& entries)
{
    using Pointer = typename Entries::value_type;
    std::vector<Pointer> kept;
    for (auto* entry : entries) {
        bool foreign{};
        if (entry) {
            std::uintptr_t* table;
            std::memcpy(&table, entry, sizeof(table));
            const auto type = reinterpret_cast<std::uint32_t(*)(const void*)>(table[4])(entry);
            if (type == 2) {
                std::uint8_t point;
                // entryPoint is at 0x10; FO4's last entry point is 0x9D.
                std::memcpy(&point, reinterpret_cast<const std::byte*>(entry) + 0x10, sizeof(point));
                foreign = point > 0x9D;
            }
        }
        if (!foreign) kept.push_back(entry);
    }
    const auto removed = entries.size() - kept.size();
    if (removed) {
        entries.clear();
        for (auto* entry : kept) entries.push_back(entry);
    }
    return removed;
}
}
