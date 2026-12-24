#pragma once
#include <algorithm>
#include <cmath>

namespace b21tfa::teamsupport {
struct Healing {
    float friendlySeconds{}, friendlyRate{};
    float medicSeconds{}, medicBurstSeconds{}, medicRate{};

    bool Friendly(unsigned rank)
    {
        if (rank < 1 || rank > 3 || friendlySeconds > 0) return false;
        friendlySeconds = 3;
        friendlyRate = static_cast<float>(3 + 3 * rank);
        return true;
    }
    void Medic(unsigned rank, unsigned kind)
    {
        if (rank < 1 || rank > 3 || kind < 1 || kind > 3) return;
        medicRate = static_cast<float>(1U << (kind - 1)) * (.25F + .25F * rank);
        medicSeconds = 20;
        medicBurstSeconds = 2;
    }
    float Tick(float delta)
    {
        if (!std::isfinite(delta) || delta <= 0) return 0;
        float amount{};
        const auto take = [&](float& remaining, float rate) {
            const float elapsed = std::min(delta, remaining);
            remaining -= elapsed;
            amount += elapsed * rate;
        };
        take(friendlySeconds, friendlyRate);
        take(medicSeconds, medicRate);
        take(medicBurstSeconds, medicRate * 5);
        return amount / 100;
    }
    bool Active() const { return friendlySeconds > 0 || medicSeconds > 0; }
};
inline bool Down(unsigned state) { return state == 7 || state == 8; }
inline bool Nearby(float squaredDistance, float radius)
{
    return std::isfinite(squaredDistance) && squaredDistance >= 0 && radius > 0 && squaredDistance <= radius * radius;
}
}
