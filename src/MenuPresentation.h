#pragma once

#include "pch.h"
#include "MenuPresentationRules.h"
#include "fusionframework/TextureArchive.h"

namespace b21tfa::menupresentation {

// BSScaleformManager::LoadMovie: OG (1526234, 1.10.163 0x2110ad0) ends at the background alpha; AE (2287422,
// 1.11.240 0x1b1b1d0) adds the 16:9 clamp flag it forwards to InitMovieViewport. Forward it untouched: OG never
// reads that stack slot.
using LoadMovie = bool (*)(RE::BSScaleformManager*, RE::IMenu&,
    Scaleform::Ptr<Scaleform::GFx::Movie>&, const char*, const char*,
    RE::BSScaleformManager::ScaleModeType, float, bool);

bool InstallEarly();
void Install();

// RGBA pixels for the loading screen backdrop (empty: none).
struct Image {
    std::uint32_t width{}, height{};
    std::vector<std::uint8_t> rgba;
};
// A photo when [Menus] bPhotoLoadingScreens, else an FO76 background when bFO76LoadingScreens; empty leaves the game's
// own 3D model. Fusion HUD lays it under its load screen (HudProvider/MainMenuHud.cpp). With BACUP's LoadingScreens
// catalog the background is the FO76 screen whose conditions pass for a load into `destination` (may be null), and
// `text` gets its tip.
Image LoadingImage(const RE::BGSLocation* destination, std::string& text);

// FO76's title Vault Boy art from BACUP's menu-presentation catalog: a PNG (relative to Data) and its box on the selected
// large row (stage units from the row's label left edge and banner top).
struct TitleArt {
    std::string label;
    std::string path;
    float x{}, y{}, width{}, height{};
    int frames = 1, columns = 1;  // the file is a sheet of `frames` cells, `columns` across, row by row
    float fps = 30;
    bool loop = true;  // false: holds the last frame
};
// What Fusion HUD's title menu plays and shows (HudProvider/MainMenuHud.cpp): a theme (music + loop video) picked anew
// on each call, and the title art. Empty without a BACUP conversion.
struct MainMenuMedia {
    std::optional<MediaPair> pair;
    std::vector<TitleArt> art;
};
MainMenuMedia PickMainMenuMedia();

// The converted SeventySix texture archives (FO76 loading backgrounds, Photo Mode frames and textures). The engine's
// BSResourceNiBinaryStream can't open entries of these DX10 archives.
const fusionframework::archives::TextureArchiveIndex& SeventySixTextures();

}
