#pragma once

#include "fusionhud/HudOverlays.h"

#include <optional>
#include <string>
#include <vector>

namespace b21tfa::reputation {
bool Install();
void BeforeLoad();
void OnGameLoaded();
struct Standing {
    std::string code, name, tier;
    float value{}, progress{}, remaining{};
    bool maximum{};
    int tierIndex{};
};
std::vector<Standing> Snapshot();
// The meter or level-up banner the native HUD shows now; ages it while `gameplay`, plays its sound and
// retires it when its animation ends. UI thread (StatusHUD's paint).
std::optional<fusionui::screens::hud::ReputationUpdate> AdvanceHUD(float delta, bool gameplay);
}
