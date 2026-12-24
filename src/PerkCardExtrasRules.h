#pragma once
#include <algorithm>
#include <array>
#include <cmath>

namespace b21tfa::perkextras {
struct ChargeLease {
    std::array<float, 2> original{}, applied{};
    float multiplier{};
    void Restore(float& charge, float& delay) const {
        if (multiplier && charge == applied[0]) charge = original[0];
        if (multiplier && delay == applied[1]) delay = original[1];
    }
    void Apply(float& charge, float& delay, float bonus) {
        if (bonus == multiplier) return;
        Restore(charge, delay);
        multiplier = std::isfinite(bonus) ? std::max(0.0F, bonus) : 0;
        original = {charge, delay};
        applied = {charge / (1 + multiplier), delay / (1 + multiplier)};
        charge = applied[0]; delay = applied[1];
    }
};
}
