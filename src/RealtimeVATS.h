#pragma once

#include "fusionhud/Codec.h"

#include <optional>
#include <vector>

namespace RE { class Actor; class HitData; }

namespace b21tfa::realtimevats {
    void Install();
    void BeforeLoad();
    bool SessionActive();
    struct HudParts {
        fusionui::screens::hud::VatsOverlay look;
        std::vector<fusionhud::codec::WorldPoint> points;
    };
    // The session's limb labels (the FO76 look and each limb's world point) while the HUD is `shown`. UI thread.
    std::optional<HudParts> AdvanceHUD(float delta, bool shown);
    bool SpendingActionPoints();
    void OnHit(RE::Actor* target, RE::HitData* hit);
}
