#pragma once
#include "TalesSettings.h"
#include "fusionui/FusionUI.h"
#include "fusionui/screens/Style.h"
#include "HudProvider/Adapters.h"

#include <chrono>

namespace b21tfa::talesui {
    // [Menus] sStyle ("hud" resolved to Fusion HUD's style), re-read at most once a second.
    inline fusionui::modern::theme::Family StyleFamily() {
        using Clock = std::chrono::steady_clock;
        static auto nextRead = Clock::time_point{};
        static auto family = fusionui::modern::theme::Family::Fallout76;
        const auto now = Clock::now();
        if (now >= nextRead) {
            family = fusionui::screens::GameFamily(fusionhudprovider::Style());
            nextRead = now + std::chrono::seconds(1);
        }
        return family;
    }

    // The FO4 style keeps Fallout 4's own HUD frame and reticle, title/pause list and loading screen (Tales swaps the menu movie
    // and music); Tales' HUD additions still draw over FO4's HUD.
    inline bool StockFo4Style() { return StyleFamily() == fusionui::modern::theme::Family::Fallout4; }

    class Client : public fusionui::Client {
    protected:
        // The family this client draws in; [Menus] sStyle unless the client says otherwise.
        virtual fusionui::modern::theme::Family Family() const { return StyleFamily(); }

    private:
        bool PrepareAppearance() override {
            namespace theme = fusionui::modern::theme;
            const auto family = Family();
            fusionhudprovider::ApplyHudColors(family == theme::Family::Fallout76);
            theme::SetAppearanceClient("Tales", {.family = theme::Family::Fallout76});
            auto appearance = theme::CurrentAppearance();
            if (appearance.family != family) {
                appearance.family = family;
                theme::SetAppearance(appearance, false);
            }
            return true;
        }
    };
}
