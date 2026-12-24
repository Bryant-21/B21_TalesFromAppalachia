#pragma once
#include "fusionui/screens/Style.h"
#include "fusionhud/HudExtras.h"

#include <optional>

namespace b21tfa::rewards {
void Install();
void Configure(bool quests, bool starts, bool locations);
bool Enabled();
void SetReady(bool ready);
void Clear();
// The banner the native HUD shows now; `notice` banners replace FO4's quest and location popup. UI thread,
// once per HUD frame; `delta` only ages the banner while `gameplay`.
struct Banner {
    fusionui::screens::hud::Reward reward;
    bool notice{};
};
std::optional<Banner> AdvanceHUD(float delta, bool gameplay);
void ItemListReward(const std::vector<std::string>& names);
}
