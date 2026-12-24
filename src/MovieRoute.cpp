#include "pch.h"
#include "MovieRoute.h"
#include "AlternateStart.h"
#include "MenuPresentation.h"

#include "fusionframework/Hooks.h"
#include <cstring>

namespace b21tfa::movieroute {
namespace {
// BSScaleformManager::GetMovieFilename is inlined into LoadMovie on every shipped runtime --
// its out-of-line copy has no callers, so a hook there never runs. LoadMovie is the real entry
// point, and it resolves the filename from the menu name it is handed.
menupresentation::LoadMovie loadMovie{};

bool LoadMovieHook(RE::BSScaleformManager* manager, RE::IMenu& menu,
    Scaleform::Ptr<Scaleform::GFx::Movie>& movie, const char* name, const char* objectPath,
    RE::BSScaleformManager::ScaleModeType scaleMode, float backgroundAlpha, bool clampTo16x9)
{
    // The Vault 76 start offers FO76's face presets; the swap must land before LooksMenu reads the race's preset list.
    if (name && std::strcmp(name, "LooksMenu") == 0 && alternatestart::IsCreatingCharacter())
        alternatestart::PrepareCharacterPresets();
    return loadMovie(manager, menu, movie, name, objectPath, scaleMode, backgroundAlpha, clampTo16x9);
}

bool InstallRoute()
{
    static bool routeInstalled{};
    if (routeInstalled) return true;
    if (!fusionframework::hooks::Install({RE::ID::BSScaleformManager::LoadMovie,
            reinterpret_cast<void*>(&LoadMovieHook), reinterpret_cast<void**>(&loadMovie)}, "movie route")) return false;
    routeInstalled = true;
    return true;
}
}

bool Install() { return InstallRoute(); }
}
