#pragma once
#include <cstdint>
#include <format>
#include <string>
#include <string_view>

namespace b21tfa::mapmarker {
inline std::string CampMarkerID(std::string_view plugin, std::uint32_t localID, bool legacy)
{
    if (legacy) {
        return "b21_camp";
    }
    std::uint64_t hash = 14695981039346656037ULL;
    for (unsigned char ch : plugin) {
        if (ch >= 'A' && ch <= 'Z') {
            ch += 'a' - 'A';
        }
        hash = (hash ^ ch) * 1099511628211ULL;
    }
    return std::format("b21_camp_{:016x}_{:06x}", hash, localID);
}
}
