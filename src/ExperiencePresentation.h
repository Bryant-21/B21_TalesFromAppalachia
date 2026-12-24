#pragma once

#include "ExperiencePresentationQueue.h"

#include <cstdint>
#include <optional>

namespace b21tfa::experience {
bool Install();
void BeforeLoad();
void OnGameLoaded();
void SetHUDReady(bool ready);
// The XP change the native HUD meter shows now, after dropping the `completed` sequence; plays the level-up cue. UI thread.
std::optional<Change> AdvanceHUD(std::uint32_t completed, float delta);
}
