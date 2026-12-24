#include "pch.h"
#include "HudProvider/Adapters.h"
#include "TalesSettings.h"

#include "fusionui/GameStyle.h"
#include "fusionui/modern/AppearanceCodec.h"

#include <chrono>
#include <mutex>
#include <string>

namespace b21tfa::fusionhudprovider {
namespace {
std::mutex mutex;
std::string style;
}

// "hud" is the shared game style (gamestyle::Current, which leaves providers out: with the HUD on "auto" it follows this
// very value, so asking the HUD would chase itself), Fallout 76 for modern.
const char* Style()
{
    using Clock = std::chrono::steady_clock;
    static Clock::time_point nextRead{};
    std::scoped_lock lock(mutex);
    if (const auto now = Clock::now(); now >= nextRead) {
        style = settings::Load().GetString("Menus", "sStyle", "hud");
        if (style == "hud") {
            const auto family = fusionui::gamestyle::Current().family;
            style = family == fusionui::modern::theme::Family::Modern ? "fo76" : fusionui::modern::appearance::FamilyName(family);
        }
        nextRead = now + std::chrono::seconds(1);
    }
    return style.c_str();
}

void ApplyHudColors(bool fo76Family)
{
    namespace theme = fusionui::fo76::theme;
    const auto shared = fusionui::gamestyle::Current();
    theme::SetScheme(fo76Family ? shared.scheme : theme::ColorScheme::Hud);
    theme::SetHighlight(shared.highlight);
}
}
