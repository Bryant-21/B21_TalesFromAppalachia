#pragma once

#include <functional>

namespace b21tfa::hotkey {

// How long the Camp hotkey must be held before the callback fires.
inline constexpr float kHoldSeconds = 0.4F;

// Registers the input sink that watches the Camp hotkey (hotkeys::Matches "Camp"). a_onHold fires once each time it is
// held past kHoldSeconds, and only while no menu is open and the game is not paused -
// pressing the button inside a menu must never fire. Consumes nothing and never sets
// ButtonEvent::disabled, so vanilla input is unaffected. Idempotent.
bool Install(std::function<void()> a_onHold);

} // namespace b21tfa::hotkey
