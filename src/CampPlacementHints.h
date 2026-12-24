#pragma once

#include "PlacementPrompts.h"

#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace b21tfa::placementhints {

std::string PositionSubtitle();

// Whether placement prompts show a controller's buttons, by Fusion's Button prompts setting.
bool GamepadPrompts();

// Display name of the first bound key among a_events in the workshop input context, for the
// device the prompts show, or a_fallback.
std::string Binding(std::initializer_list<std::string_view> a_events, const char* a_fallback);

// Place / Rotate / Distance / Cancel - the prompts every in-world placement mode shares.
std::vector<placementhud::Prompt> BasePrompts();

void Show();

} // namespace b21tfa::placementhints
