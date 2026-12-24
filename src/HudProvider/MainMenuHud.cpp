#include "pch.h"
#include "HudProvider/Adapters.h"
#include "MenuPresentation.h"
#include "TalesSettings.h"
#include "TalesUiClient.h"

#include <algorithm>
#include <string>

// Fusion HUD's title menu: FO76's theme (music and its loop video) and the title Vault Boys from the BACUP conversion.
// Without a conversion nothing is claimed and the stock theme and video stay. Its load screen: a photo or FO76 background
// in every style but Fallout 4's, which keeps the game's own 3D model.
namespace b21tfa::fusionhudprovider {
namespace {
// Handed to Fusion HUD; alive until the next menuMedia call (main thread only).
menupresentation::MainMenuMedia media;
std::string music, video;
// Fusion HUD copies the pixels and the tip during loadScreen; kept until the next call.
menupresentation::Image backdrop;
std::string tip;
}

void LoadScreen(FUSIONHUD_LoadScreen* out)
{
    // An older Fusion HUD's struct ends before `location` and `text`.
    const bool extended = out->size >= offsetof(FUSIONHUD_LoadScreen, text) + sizeof(out->text);
    const auto* destination = extended ? static_cast<const RE::BGSLocation*>(out->location) : nullptr;
    tip.clear();
    // A C callback: nothing may throw back into Fusion HUD.
    try {
        backdrop = talesui::StockFo4Style() ? menupresentation::Image{} : menupresentation::LoadingImage(destination, tip);
    } catch (const std::exception& e) {
        static bool warned = false;
        if (!std::exchange(warned, true)) spdlog::warn("loading screen: no Tales backdrop: {}", e.what());
        backdrop = {};
        tip.clear();
    }
    if (backdrop.rgba.empty()) return;
    out->rgba = backdrop.rgba.data();
    out->width = backdrop.width;
    out->height = backdrop.height;
    out->hideModel = 1;
    if (extended && !tip.empty()) out->text = tip.c_str();
}

void MainMenuMedia(FUSIONHUD_MenuMedia* out, FUSIONHUD_MenuArtSink* sink)
{
    media = menupresentation::PickMainMenuMedia();
    if (media.pair) {
        const auto config = settings::Load();
        music = media.pair->music.generic_string();
        video = media.pair->loop.generic_string();
        out->music = music.c_str();
        out->musicVolume = config.GetBool("Menus", "bMuteMenuMusic", false)
                               ? 0.0F : std::clamp(static_cast<float>(config.GetFloat("Menus", "fMenuMusicVolume", 1.0F)), 0.0F, 1.0F);
        out->musicFadeMs = std::clamp(static_cast<int>(config.GetInt("Menus", "iMenuMusicFadeMs", 1500)), 0, 10000);
        out->video = video.c_str();
        out->set |= FUSIONHUD_MENU_MUSIC | FUSIONHUD_MENU_VIDEO;
    }
    for (const auto& art : media.art) {
        const FUSIONHUD_MenuArt row{sizeof(FUSIONHUD_MenuArt), art.label.c_str(), art.path.c_str(), art.x, art.y, art.width, art.height,
                                    art.frames, art.columns, art.fps, art.loop ? 1 : 0};
        sink->add(sink->host, &row);
    }
}
}
