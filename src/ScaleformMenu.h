#pragma once

#include "fusionui/FusionUI.h"

#include <RE/B/BSInputDeviceManager.h>
#include <RE/B/BSScaleformManager.h>
#include <RE/B/BSSystemFileStreamer.h>
#include <RE/I/IMenu.h>
#include <RE/S/Setting.h>
#include <Scaleform/G/GFx_Loader.h>
#include <Scaleform/G/GFx_MovieDef.h>
#include <Scaleform/P/Ptr.h>

#include <array>
#include <initializer_list>
#include <optional>
#include <string>

namespace b21tfa::scaleformmenu {

inline bool SuppressFocusRect(Scaleform::GFx::Movie& movie)
{
    using Value = Scaleform::GFx::Value;
    for (const auto* path : {"root1", "root"}) {
        Value root, stage;
        if (!movie.GetVariable(&root, path) || !root.IsObject()) continue;
        const bool rootSet = root.SetMember("focusRect", Value(false));
        if (root.GetMember("stage", &stage) && stage.IsObject() &&
                stage.SetMember("stageFocusRect", Value(false)) && rootSet) return true;
    }
    return false;
}

// BSScaleformManager::InitMovieViewport takes a fifth `bool` on AE (4494254, 1.11.240 0x1b1bb30) that clamps the
// viewport to 16:9 on wider screens; OG (206895, 1.10.163 0x2111210) takes four. CommonLib's wrapper and LoadMovieEx
// pass four, leaving AE's flag as stack garbage. Tales movies carry their own 21:9/32:9 layouts, so AE gets OG's
// full-width viewport.
inline void InitMovieViewport(RE::BSScaleformManager& manager, Scaleform::GFx::Movie& movie)
{
    // NG 1.10.984 (2287430) never reads a fifth argument, like OG.
    if (!REX::FModule::IsRuntimeAE()) {
        static REL::Relocation<void (*)(RE::BSScaleformManager*, Scaleform::GFx::Movie&, float, float)> og{
            RE::ID::BSScaleformManager::InitMovieViewport};
        og(&manager, movie, 1.0F, 1.0F);
        return;
    }
    static REL::Relocation<void (*)(RE::BSScaleformManager*, Scaleform::GFx::Movie&, float, float, bool)> ae{
        RE::ID::BSScaleformManager::InitMovieViewport};
    ae(&manager, movie, 1.0F, 1.0F, false);
}

// CommonLib's LoadMovieEx with a runtime-correct InitMovieViewport.
inline bool Load(RE::BSScaleformManager& manager, RE::IMenu& menu, std::string_view path)
{
    static REL::Relocation<RE::SettingT<RE::INISettingCollection>*> fileUncacheOnMenuOpen{
        RE::ID::BSScaleformManager::FileUncacheOnMenuOpen};
    if (fileUncacheOnMenuOpen && fileUncacheOnMenuOpen->GetBinary()) RE::BSSystemFileStreamer::UncacheAll(true);
    REX::TEnumSet loadConstants{Scaleform::GFx::Loader::LoadConstants::kKeepBindData,
        Scaleform::GFx::Loader::LoadConstants::kWaitFrame1};
    const auto movieDef = Scaleform::Ptr{manager.loader->CreateMovie(path.data(), loadConstants.get())};
    if (!movieDef) return false;
    movieDef->Release();
    auto& movie = menu.uiMovie;
    movie.reset(movieDef->CreateInstance(true));
    if (!movie) return false;
    movie->Release();
    movie->SetViewScaleMode(RE::BSScaleformManager::ScaleModeType::kShowAll);
    movie->SetBackgroundAlpha(0.0F);
    menu.DoAdvanceMovie(0.0F);
    menu.RefreshPlatform();
    InitMovieViewport(manager, *movie);
    menu.OnSetSafeRect();
    if (!SuppressFocusRect(*movie)) spdlog::warn("Scaleform focus safeguard unavailable for {}", path);
    return true;
}

inline bool GamepadInUse()
{
    const auto* input = RE::BSInputDeviceManager::GetSingleton();
    return input && input->IsGamepadConnected();
}

// Whether prompts show a controller's buttons while `gamepadInUse`, by Fusion's Button prompts setting.
inline bool GamepadPrompts(bool gamepadInUse)
{
    using fusionui::Device;
    return fusionui::PromptDevice(gamepadInUse ? Device::Gamepad : Device::KeyboardMouse) == Device::Gamepad;
}

// A movie's button hints and its card grids both go by SetPlatform's controller argument, and the grids ignore the
// mouse on a pad: the hints get the buttons to show, the grids keep `gridGamepad`.
class PromptButtons
{
    using Value = Scaleform::GFx::Value;

public:
    // `reset`: the movie was just given new data, and the device in use with it. True when the buttons were set.
    bool Show(Scaleform::GFx::Movie& movie, Value& menu, bool gamepadInUse, bool gridGamepad, bool reset,
        std::initializer_list<const char*> hintClips)
    {
        const bool prompts = GamepadPrompts(gamepadInUse);
        const std::array state{gamepadInUse, prompts};
        if (!reset && shown_ == state) return false;
        shown_ = state;
        const auto platform = [&](bool controller) {
            return std::array{Value(gamepadInUse ? 1U : 0U), Value(false), Value(controller ? 1U : 0U), Value(0U)};
        };
        const auto hints = platform(prompts), grids = platform(gridGamepad);
        menu.Invoke("SetPlatform", nullptr, hints.data(), 4);
        if (prompts == gridGamepad) return true;
        Value event;
        movie.CreateObject(&event, "Shared.AS3.Events.PlatformChangeEvent", grids.data(), 4);
        if (!event.IsObject() || !menu.Invoke("dispatchEvent", nullptr, &event, 1)) {
            spdlog::warn("button prompts: platform event unavailable; this menu's prompts follow the device in use");
            menu.Invoke("SetPlatform", nullptr, grids.data(), 4);
            return true;
        }
        for (const std::string path : hintClips) {
            Value clip = menu;
            for (std::size_t from = 0; from < path.size() && clip.IsObject();) {
                const auto dot = std::min(path.find('.', from), path.size());
                Value next;
                clip.GetMember(path.substr(from, dot - from).c_str(), &next);
                clip = next;
                from = dot + 1;
            }
            SetBelow(clip, hints);
        }
        return true;
    }

private:
    static void SetBelow(Value& clip, const std::array<Value, 4>& platform)
    {
        if (!clip.IsDisplayObject()) return;
        if (clip.HasMember("SetPlatform")) clip.Invoke("SetPlatform", nullptr, platform.data(), 4);
        Value count;
        if (!clip.GetMember("numChildren", &count)) return;
        const int children = count.IsInt() ? count.GetInt() : count.IsNumber() ? static_cast<int>(count.GetNumber()) : 0;
        for (int at = 0; at < children; ++at) {
            Value child;
            const Value index(at);
            if (clip.Invoke("getChildAt", &child, &index, 1)) SetBelow(child, platform);
        }
    }

    std::optional<std::array<bool, 2>> shown_;
};

}
