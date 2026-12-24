#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace b21tfa::keypad {
inline std::optional<std::int32_t> ParseCode(std::string_view input, unsigned digits)
{
    if (digits < 1 || digits > 8 || input.size() != digits) return {};
    std::int32_t code = 0;
    for (const char digit : input) {
        if (digit < '0' || digit > '9') return {};
        code = code * 10 + digit - '0';
    }
    return code;
}
}
