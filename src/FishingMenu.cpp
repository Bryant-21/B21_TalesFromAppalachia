#include "pch.h"
#include "ScaleformMenu.h"
#include "HotkeyCatalog.h"
#include "FishingMenu.h"
#include "HudProvider/Adapters.h"
#include "HudProvider/Provider.h"
#include "fusionui/GameStyle.h"
#include <RE/H/HUDMenuUtils.h>

#include <atomic>
#include <mutex>

namespace b21tfa::fishing::menu {
namespace {

using Value = Scaleform::GFx::Value;
constexpr auto kName = "B21_TFAFishingMenu";
constexpr auto kHintName = "B21_TFAFishingHint";
std::atomic_bool hintAvailable{};
std::atomic_bool hintFishing{};
std::atomic_bool hintFailed{};
std::mutex frameMutex;
Frame frame;
std::uint64_t closeGeneration{};
bool closeRequested{};

// The movies' tint as 0xRRGGBB: the HUD colour, or FO76's default HUD colour while Tales draws in the Fallout 76 style
// under the Fallout 76 colour scheme (TalesUiClient sets the same scheme for Tales' own screens).
std::uint32_t HudColor()
{
    namespace theme = fusionui::fo76::theme;
    if (fusionui::screens::GameFamily(fusionhudprovider::Style()) == fusionui::modern::theme::Family::Fallout76 &&
        fusionui::gamestyle::Current().scheme == theme::ColorScheme::Fo76) {
        constexpr auto rgb = theme::kFo76DefaultHud;
        return (rgb >> IM_COL32_R_SHIFT & 0xFF) << 16 | (rgb >> IM_COL32_G_SHIFT & 0xFF) << 8 | (rgb >> IM_COL32_B_SHIFT & 0xFF);
    }
    const auto color = RE::HUDMenuUtils::GetGameplayHUDColor();
    const auto channel = [](float value) { return static_cast<std::uint32_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f); };
    return channel(color.r) << 16 | channel(color.g) << 8 | channel(color.b);
}

void RequestClose(std::uint64_t generation)
{
    std::lock_guard lock(frameMutex);
    if (frame.generation != generation) return;
    closeGeneration = generation;
    closeRequested = true;
}

class Menu : public RE::IMenu {
public:
    Menu()
    {
        {
            std::lock_guard lock(frameMutex);
            generation_ = frame.generation;
        }
        menuName = kName;
        menuFlags.set(RE::UI_MENU_FLAGS::kRequiresUpdate);
        inputContext = RE::UserEvents::INPUT_CONTEXT_ID::kNone;
        depthPriority = RE::UI_DEPTH_PRIORITY::kGameMessage;
        auto* manager = RE::BSScaleformManager::GetSingleton();
        if (!manager || !b21tfa::scaleformmenu::Load(*manager, *this,
                "Interface/B21/TalesFromAppalachia/Fishing/fishingmenu.swf")) {
            Fail("converted movie is missing or could not load");
            return;
        }
        for (const auto* root : {"root1", "root"}) {
            Value candidate;
            if (uiMovie->GetVariable(&candidate, root) && candidate.IsObject() && candidate.HasMember("B21SetData")) {
                SetMenuCodeObject(*uiMovie, root);
                RefreshPlatform();
                break;
            }
        }
        if (!menuObj.IsObject()) Fail("converted movie has no B21SetData bridge");
    }

    static RE::IMenu* Create(const RE::UIMessage&) { return new Menu(); }
    bool ShouldHandleEvent(const RE::InputEvent*) override { return false; }
    void MapCodeObjectFunctions() override { MapCodeMethodToASFunction("FishingEvent", 0); }

    void Call(const Params& args) override
    {
        if (args.argCount != 2 || !args.args[0].IsString()) return;
        const std::string_view event{args.args[0].GetString()};
        if (event == "Fishing::CloseMenu") RequestClose(generation_);
        else if (event == "GlobalFunc::playMenuSound") RE::UIUtils::PlayMenuSound("UIMenuCancel");
    }

    void OnRemovedFromMenuStack() override
    {
        RequestClose(generation_);
        RE::IMenu::OnRemovedFromMenuStack();
    }

    void AdvanceMovie(float delta, std::uint64_t time) override
    {
        if (uiMovie && menuObj.IsObject()) {
            Frame snapshot;
            {
                std::lock_guard lock(frameMutex);
                snapshot = frame;
            }
            if (snapshot.generation == generation_) {
                Value data, bait;
                uiMovie->CreateObject(&data);
                uiMovie->CreateArray(&bait);
                data.SetMember("gameState", Value(snapshot.state));
                data.SetMember("selectedBaitIndex", Value(snapshot.selectedBait));
                data.SetMember("sliceSize", Value(snapshot.slicePercent));
                data.SetMember("sliceAngle", Value(snapshot.sliceAngle));
                data.SetMember("fishAngle", Value(snapshot.fishRadians));
                data.SetMember("fishProgress", Value(snapshot.fishProgress));
                data.SetMember("fishInSlice", Value(snapshot.fishInSlice));
                data.SetMember("canHook", Value(snapshot.canHook));
                data.SetMember("joystickDotAngle", Value(snapshot.joystickAngle));
                data.SetMember("joystickDotProgress", Value(snapshot.joystickProgress));
                data.SetMember("hudColor", Value(HudColor()));
                for (const auto& item : snapshot.bait) {
                    Value entry;
                    uiMovie->CreateObject(&entry);
                    entry.SetMember("text", Value(item.name.c_str()));
                    entry.SetMember("count", Value(item.count));
                    entry.SetMember("formID", Value(item.formID));
                    entry.SetMember("isRegionSpecific", Value(item.regionSpecific));
                    bait.PushBack(entry);
                }
                // The movie takes no input, so its platform is only the buttons it shows.
                const bool prompts = scaleformmenu::GamepadPrompts(scaleformmenu::GamepadInUse());
                Value args[]{data, bait, Value(prompts ? 1U : 0U), Value(delta)};
                Value applied;
                if (!menuObj.Invoke("B21SetData", &applied, args, 4)) Fail("B21SetData invocation failed");
                else if (applied.IsBoolean() && !applied.GetBoolean()) Fail("movie did not display the fishing state");
                else if (lastState_ != snapshot.state) {
                    spdlog::info("fishing menu: state {} (display confirmed={})", snapshot.state,
                                 applied.IsBoolean() && applied.GetBoolean());
                    lastState_ = snapshot.state;
                }
            }
        }
        RE::IMenu::AdvanceMovie(delta, time);
    }

private:
    void Fail(const char* reason)
    {
        spdlog::error("fishing menu: {}", reason);
        RequestClose(generation_);
        Hide();
    }
    std::uint64_t generation_{};
    std::uint32_t lastState_{UINT32_MAX};
};

class Hint : public RE::IMenu {
public:
    Hint()
    {
        menuName = kHintName;
        menuFlags.set(RE::UI_MENU_FLAGS::kRequiresUpdate, RE::UI_MENU_FLAGS::kAllowSaving,
            RE::UI_MENU_FLAGS::kDontHideCursorWhenTopmost, RE::UI_MENU_FLAGS::kAdvancesUnderPauseMenu);
        inputContext = RE::UserEvents::INPUT_CONTEXT_ID::kNone;
        depthPriority = RE::UI_DEPTH_PRIORITY::kHUD;
        auto* manager = RE::BSScaleformManager::GetSingleton();
        if (!manager || !b21tfa::scaleformmenu::Load(*manager, *this, "Interface/B21/TalesFromAppalachia/FishingHint.swf"))
            Fail("original hint movie could not load");
    }

    static RE::IMenu* Create(const RE::UIMessage&) { return new Hint(); }
    bool ShouldHandleEvent(const RE::InputEvent*) override { return false; }

    RE::UI_MESSAGE_RESULTS ProcessMessage(RE::UIMessage& message) override
    {
        if (*message.type == RE::UI_MESSAGE_TYPE::kScaleformEvent) return RE::UI_MESSAGE_RESULTS::kPassOn;
        return RE::IMenu::ProcessMessage(message);
    }

    void AdvanceMovie(float delta, std::uint64_t time) override
    {
        RE::IMenu::AdvanceMovie(delta, time);
        if (!menuObj.IsObject() && uiMovie) {
            for (const char* path : {"root1", "root"}) {
                Value root;
                if (uiMovie->GetVariable(&root, path) && root.IsObject() && root.HasMember("SetHint")) {
                    menuObj = root;
                    break;
                }
            }
            if (!menuObj.IsObject() && ++bindFrames_ == 3) Fail("SetHint root missing");
        }
        if (!menuObj.IsObject()) return;
        const auto* ui = RE::UI::GetSingleton();
        const auto* main = RE::Main::GetSingleton();
        // With Fusion HUD the hints ride its rollover; this box only stands in without it.
        const bool visible = hintAvailable && !fusionhudprovider::Present() && ui && main && main->gameActive && !main->freezeTime &&
            ui->menuMode == 0 && ui->itemMenuMode.load_unchecked() == 0;
        const auto keyName = hotkeys::HintName("Water");
        Value args[]{Value(visible), Value(HudColor()),
            Value(keyName.c_str()), Value(hintFishing.load())};
        if (!menuObj.Invoke("SetHint", nullptr, args, 4)) Fail("SetHint invocation failed");
    }

private:
    void Fail(const char* reason)
    {
        spdlog::error("fishing hint: {}", reason);
        hintFailed = true;
        ShowAvailability(false);
    }
    unsigned bindFrames_{};
};

}

void Register()
{
    if (auto* ui = RE::UI::GetSingleton()) {
        ui->RegisterMenu(kName, Menu::Create);
        ui->RegisterMenu(kHintName, Hint::Create);
    }
}

void ShowAvailability(bool available, bool fishing)
{
    hintFishing = fishing;
    available = available && !hintFailed;
    if (hintAvailable.exchange(available) == available) return;
    if (auto* queue = RE::UIMessageQueue::GetSingleton())
        queue->AddMessage(kHintName, available ? RE::UI_MESSAGE_TYPE::kShow : RE::UI_MESSAGE_TYPE::kHide);
}

void Show(Frame next)
{
    {
        std::lock_guard lock(frameMutex);
        frame = std::move(next);
        closeRequested = false;
    }
    if (auto* queue = RE::UIMessageQueue::GetSingleton()) queue->AddMessage(kName, RE::UI_MESSAGE_TYPE::kShow);
}

void Publish(Frame next)
{
    std::lock_guard lock(frameMutex);
    if (frame.generation == next.generation) frame = std::move(next);
}

void Hide()
{
    if (auto* queue = RE::UIMessageQueue::GetSingleton()) queue->AddMessage(kName, RE::UI_MESSAGE_TYPE::kHide);
}

bool TakeCloseRequest(std::uint64_t generation)
{
    std::lock_guard lock(frameMutex);
    if (!closeRequested || closeGeneration != generation) return false;
    closeRequested = false;
    return true;
}

}
