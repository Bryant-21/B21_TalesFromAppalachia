#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <utility>

namespace b21tfa::campbuild {
struct FormKey {
    std::string plugin;
    std::uint32_t object{};
    bool operator==(const FormKey&) const = default;
};

// BACUP converts each FO76 workshop thumbnail under its source object's ID, which SeventySix keeps.
// BSTextureDB keeps a "textures\" prefix only when it matches exactly; "Textures/..." gained a second one.
inline std::string IconTexture(const FormKey& object)
{
    return object.plugin == "seventysix.esm" && object.object ?
        std::format("textures\\interface\\workshopicons\\{:08x}.dds", object.object) : std::string{};
}

// Category icon labels for SeventySix's main category keywords.
inline std::string CategoryIcon(const FormKey& keyword)
{
    static constexpr std::pair<std::uint32_t, const char*> kIcons[]{
        {0x8229DA, "History"}, {0x8229DD, "Quest"}, {0x8229DE, "C.A.M.P. PIECES"}, {0x8229DF, "Defense"},
        {0x8229E0, "Power"}, {0x845118, "LIGHTS"}, {0x8229E1, "Resources"}, {0x822A19, "UTILITY"},
        {0x8229E2, "Furniture"}, {0x8229E3, "DECORATIONS"}, {0x8229E4, "WALL DECOR"}, {0x8229E5, "Storage"},
        {0x8229E6, "Structure"}, {0x8229E7, "Dwellers"}, {0x840CA4, "Edit"}, {0x840CA5, "Wallpapers"},
        {0x840CA6, "Lock"}, {0x840CA3, "Blueprint"}, {0x8447D6, "Replace"}};
    // A FO4 root sub-menu's node takes its form list's first keyword (WorkshopMenuMain 106DA2); FO76 has no
    // Cages, Raider or Creation Club category, so those take the nearest frame.
    static constexpr std::pair<std::uint32_t, const char*> kFallout4Icons[]{
        {0x05B0C6, "Structure"}, {0x22F107, "Furniture"}, {0x06D5A3, "DECORATIONS"}, {0x05B0C4, "Power"},
        {0x118F63, "Defense"}, {0x05B0C5, "Resources"}, {0x1102F9, "UTILITY"}, {0x11FBD3, "Quest"},
        {0x12E2C7, "UTILITY"}, {0x249E4E, "Dwellers"}, {0x24A00A, "Defense"}, {0x24A0DD, "FO1st"}};
    const auto lookup = [&](const auto& icons) {
        const auto found = std::ranges::find(icons, keyword.object, &std::pair<std::uint32_t, const char*>::first);
        return found != std::end(icons) ? std::string(found->second) : std::string{};
    };
    if (keyword.plugin == "seventysix.esm") return lookup(kIcons);
    if (keyword.plugin == "fallout4.esm") return lookup(kFallout4Icons);
    // Tales' own root category (B21_TFA_WorkshopMenuKeyword) holds CAMP pieces, so it takes their frame.
    if (keyword.plugin == "b21_talesfromappalachia.esm" && keyword.object == 0x000804) return "C.A.M.P. PIECES";
    return {};
}

// The fusionui icon key (camp.category.*) for a category icon label (CategoryIcon).
inline std::string CategoryIconKey(std::string_view frame)
{
    static constexpr std::pair<std::string_view, std::string_view> kKeys[]{
        {"Structure", "camp.category.structures"}, {"C.A.M.P. PIECES", "camp.category.camp"},
        {"Furniture", "camp.category.furniture"}, {"DECORATIONS", "camp.category.decor"}, {"WALL DECOR", "camp.category.walldecor"},
        {"Wallpapers", "camp.category.wallpapers"}, {"Power", "camp.category.power"}, {"LIGHTS", "camp.category.lights"},
        {"Defense", "camp.category.defense"}, {"Resources", "camp.category.resources"}, {"UTILITY", "camp.category.crafting"},
        {"Storage", "camp.category.containers"}, {"History", "camp.category.history"}, {"Quest", "camp.category.quest"},
        {"Dwellers", "camp.category.dwellers"}, {"FO1st", "camp.category.fo1st"}, {"Edit", "camp.category.edit"},
        {"Lock", "camp.category.lock"}, {"Blueprint", "camp.category.blueprint"}, {"Replace", "camp.category.replace"}};
    const auto found = std::ranges::find(kKeys, frame, &std::pair<std::string_view, std::string_view>::first);
    return std::string(found != std::end(kKeys) ? found->second : "camp.category.misc");
}

// SeventySix's Workshop2_MainCategory_Wallpapers: FO76's WALLPAPERS Modify category.
inline constexpr std::uint32_t kWallpaperCategory = 0x840CA5;
}
