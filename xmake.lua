
includes("lib/commonlibf4")
local fusionframework_dir = os.getenv("FUSIONFRAMEWORK_DIR") or "extern/fusion-framework-fo4"
local fusionhud_dir = os.getenv("FUSIONHUD_DIR") or "."
includes(path.join(fusionframework_dir, "xmake.lua"))

local minhook = fusionframework_minhook_dir()
add_includedirs(path.join(fusionframework_dir, "include"))
set_project("B21_TalesFromAppalachia")
set_version("4.0.0")
set_languages("c++23")
set_encodings("utf-8")
set_warnings("allextra")

add_rules("mode.debug", "mode.releasedbg")
add_rules("plugin.vsxmake.autoupdate")

set_defaultmode("releasedbg")

add_requires("spdlog v1.16.0", { configs = { header_only = false, wchar = true, std_format = true } })
add_requires("nlohmann_json v3.12.0")
add_requires("zlib")

target("B21_TalesFromAppalachia")
    add_rules("commonlibf4.plugin", {
        name = "B21_TalesFromAppalachia",
        author = "B21",
        description = "Appalachia CAMP, legendary exchange, health and FO76 bow behavior runtime support"
    })
    set_basename("B21_TalesFromAppalachia")
    set_installdir("$(projectdir)")
    add_files("src/**.cpp")
    add_headerfiles("src/**.h")
    add_includedirs("src")
    add_packages("spdlog", "nlohmann_json", "zlib")
    add_defines("COMMONLIB_RUNTIMECOUNT=3")
    fusionframework_use()
    fusionui_use()
    add_includedirs("include")
    add_rules("utils.bin2c", { extensions = { ".toml" } })
    add_files("B21_TalesFromAppalachia.toml")
    add_shflags("/PDBALTPATH:B21_TalesFromAppalachia.pdb", { force = true })
    add_shflags("/PDBSTRIPPED:$(builddir)/B21_TalesFromAppalachia.stripped.pdb", { force = true })
    set_pcxxheader("src/pch.h")

    after_build(function (target)
        local plugin_dir = path.join(os.projectdir(), "F4SE/Plugins")
        os.mkdir(plugin_dir)
        os.cp(target:targetfile(), plugin_dir)
        os.cp(path.join(os.projectdir(), "B21_TalesFromAppalachia.toml"), plugin_dir)
        if os.isdir(path.join(os.projectdir(), "assets/translations")) then
            os.cp(path.join(os.projectdir(), "assets/translations/B21_TalesFromAppalachiaUI_*.txt"), plugin_dir)
        end
        local effects = path.join(plugin_dir, "B21_Legendary/legendary/effects")
        os.mkdir(effects)
        os.cp(path.join(os.projectdir(), "legendary/effects/*.json"), effects)
        local stash = path.join(plugin_dir, "FusionFramework/Stash")
        os.mkdir(stash)
        os.cp(path.join(os.projectdir(), "stash/*.json"), stash)
        local respawn = path.join(plugin_dir, "B21_Respawn/respawn")
        os.mkdir(respawn)
        os.cp(path.join(os.projectdir(), "respawn/*.json"), respawn)
        local food = path.join(plugin_dir, "B21_FoodSpoilage/FoodSpoilage")
        os.mkdir(food)
        os.cp(path.join(os.projectdir(), "foodspoilage/*.json"), food)
        local condition = path.join(plugin_dir, "B21_CND/Condition")
        os.mkdir(condition)
        os.cp(path.join(os.projectdir(), "condition/*.json"), condition)
        local pipboy = path.join(plugin_dir, "FusionFramework/PipboyModels")
        os.mkdir(pipboy)
        os.cp(path.join(os.projectdir(), "pipboy/*.json"), pipboy)
        local fishingRegions = path.join(plugin_dir, "B21_TalesFromAppalachia/FishingRegions")
        os.mkdir(fishingRegions)
        os.cp(path.join(os.projectdir(), "fishingregions/*.json"), fishingRegions)
        local workshopIcons = path.join(plugin_dir, "FusionHUD/WorkshopIcons")
        os.mkdir(workshopIcons)
        os.cp(path.join(os.projectdir(), "workshopicons/*.json"), workshopIcons)
        if os.isfile(target:symbolfile()) then
            os.cp(target:symbolfile(), plugin_dir)
        end
        local licenses = path.join(plugin_dir, "B21_TalesFromAppalachia")
        os.mkdir(licenses)
        os.cp(path.join(minhook, "LICENSE.txt"), path.join(licenses, "MinHook-LICENSE.txt"))
    end)

