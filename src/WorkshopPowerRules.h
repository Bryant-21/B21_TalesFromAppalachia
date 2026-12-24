#pragma once

#include <cmath>
#include <cstdint>

namespace b21tfa::workshoppower {
struct Reference {
    std::uint32_t baseFormID{};
    bool loaded{};
    bool disabled{};
    bool deleted{};
    float powerRequired{};
    bool wireless{};
    bool workshopLinked{};
};

inline bool ShouldReconnect(const Reference& ref, std::uint8_t sourceIndex)
{
    return sourceIndex < 0xFE && (ref.baseFormID >> 24) == sourceIndex &&
           ref.loaded && !ref.disabled && !ref.deleted &&
           std::isfinite(ref.powerRequired) && ref.powerRequired > 0 &&
           ref.wireless && ref.workshopLinked;
}
}
