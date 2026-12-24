#pragma once

#include <charconv>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace b21tfa {
template<class Lookup>
std::string ExpandPerkDescriptionGlobals(std::string_view text, Lookup lookup)
{
    std::string result;
    std::size_t cursor{};
    while (cursor < text.size()) {
        const auto start = text.find('<', cursor);
        if (start == text.npos) break;
        const auto end = text.find('>', start);
        if (end == text.npos) break;
        result.append(text.substr(cursor, start - cursor));
        auto token = text.substr(start + 1, end - start - 1);
        const bool signedValue = token.starts_with('+');
        if (signedValue) token.remove_prefix(1);
        bool replaced{};
        if (token.starts_with("GLOBAL=0x") || token.starts_with("Global=0x")) {
            token.remove_prefix(9);
            std::uint32_t id{};
            const auto parsed = std::from_chars(token.data(), token.data() + token.size(), id, 16);
            if (!token.empty() && token.size() <= 8 && parsed.ec == std::errc{} &&
                parsed.ptr == token.data() + token.size() && id > 0 && id <= 0xFFFFFF) {
                if (const auto value = lookup(id); value && std::isfinite(*value)) {
                    char buffer[64];
                    const auto formatted = std::to_chars(buffer, buffer + sizeof(buffer), *value);
                    if (formatted.ec == std::errc{}) {
                        if (signedValue && *value >= 0) result += '+';
                        result.append(buffer, formatted.ptr);
                        replaced = true;
                    }
                }
            }
        }
        if (!replaced) result.append(text.substr(start, end - start + 1));
        cursor = end + 1;
    }
    result.append(text.substr(cursor));
    return result;
}

std::string ResolvePerkDescriptionGlobals(std::string_view text, std::string_view plugin);
}
