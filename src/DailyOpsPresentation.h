#pragma once

#include "DailyOpsState.h"
#include "hud/QuestTrackerRules.h"
#include "fusionhud/HudOverlays.h"
#include <optional>
#include <string>

namespace b21tfa { namespace questtracker = fusionhud::questtracker; }

namespace b21tfa::dailyops::presentation {
void Install();
void Clear();
void Transition(const State& previous, const State& next);
void Publish(const State& state, std::string location, bool occupied, std::uint32_t target);
void SetHoldProgress(float progress);
float HUDHoldProgress();
std::optional<questtracker::Quest> HUDQuest();
// The radio flyout the native HUD shows now; plays and paces the radio lines. UI thread (StatusHUD's paint).
std::optional<fusionui::screens::hud::RadioFlyout> AdvanceHUD(float delta, bool gameplay);
}
