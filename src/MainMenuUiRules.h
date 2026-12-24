#pragma once

#include <string_view>

// Tales' title art catalog (the title / pause menus' own rules are Fusion HUD's src/menus/core).
namespace b21tfa::mainmenuui {

// A converted title art file: a PNG directly in BACUP's loose TitleArt folder, relative to Data.
constexpr bool ValidTitleArtPath(std::string_view path)
{
    constexpr std::string_view root = "F4SE/Plugins/B21_TalesFromAppalachia/menu-media/TitleArt/";
    if (!path.starts_with(root) || !path.ends_with(".png")) return false;
    path.remove_prefix(root.size());
    return path.size() > 4 && path.find_first_of("/\\:") == std::string_view::npos && path.find("..") == std::string_view::npos;
}

}
