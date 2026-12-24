#pragma once

#include <cstdint>
#include <optional>

namespace b21tfa::vendormarkers {

struct Spot
{
    std::uint32_t world{};
    float x{}, y{};
};

enum class Action { kNone, kRegister, kClear };

// Far enough that a walking vendor re-sends a few times a minute, not every poll.
inline constexpr float kMoveThreshold = 512.0F;

// `sent` is what the map was last told (nullopt: hidden), `known` false until the first send after a load.
constexpr Action Decide(bool known, const std::optional<Spot>& sent, const std::optional<Spot>& now)
{
    if (!now) return known && !sent ? Action::kNone : Action::kClear;
    if (!known || !sent || sent->world != now->world) return Action::kRegister;
    const float dx = now->x - sent->x, dy = now->y - sent->y;
    return dx * dx + dy * dy >= kMoveThreshold * kMoveThreshold ? Action::kRegister : Action::kNone;
}

} // namespace b21tfa::vendormarkers
