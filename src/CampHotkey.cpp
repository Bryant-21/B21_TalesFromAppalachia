#include "pch.h"
#include "CampHotkey.h"
#include "GameplayInput.h"
#include "HotkeyCatalog.h"
#include "fusionframework/InputHandlers.h"

// Registered with MenuControls the same way as FusionMap's MapHotkey: a non-consuming RE::BSInputEventUser that never touches
// ButtonEvent::disabled, so vanilla input is unaffected whether or not the hold fires.
//
// RE::ButtonEvent::heldDownSecs is already the cumulative hold duration the engine tracks
// for the event (RE::ButtonEvent::QHeldDown(threshold) reads it directly), so this does not
// accumulate its own timer - it just latches once QHeldDown(kHoldSeconds) goes true and
// clears the latch on release, so a held key cannot fire the callback more than once per
// hold. g_awaitingFreshPress additionally blocks that latch from firing on stale carry-over
// heldDownSecs immediately after suppression (menu/pause) ends - see its declaration below.

namespace b21tfa::hotkey {
namespace {

std::function<void()> g_onHold;
bool                  g_fired{ false };

// Set whenever a qualifying event arrives while IsSuppressed() is true, and cleared only by
// a fresh QJustPressed() or a QReleased() of the Camp key. Without this, a hold carried
// across a menu open/close (e.g. Z held while the Pip-Boy - which advertises "[Z] C.A.M.P."
// - opens and closes) would satisfy QHeldDown() the instant suppression ends on the engine's
// stale cumulative heldDownSecs, firing placement on menu close instead of requiring the
// player to press Z again once focus returns.
bool g_awaitingFreshPress{ true };

bool IsSuppressed()
{
    return !gameplayinput::Available();
}

class HoldWatch : public RE::BSInputEventUser, public RE::BSTEventSink<RE::MenuOpenCloseEvent>
{
public:
    static HoldWatch* GetSingleton()
    {
        static HoldWatch singleton;
        return std::addressof(singleton);
    }

    bool ShouldHandleEvent(const RE::InputEvent* a_event) override
    {
        return a_event && a_event->eventType == RE::INPUT_EVENT_TYPE::kButton;
    }

    void OnButtonEvent(const RE::ButtonEvent* a_event) override
    {
        if (!a_event || !hotkeys::Matches(*a_event, "Camp")) {
            return;
        }

        if (a_event->disabled || a_event->handled == RE::InputEvent::HANDLED_RESULT::kStop || IsSuppressed()) {
            g_fired = false;
            g_awaitingFreshPress = true;
            return;
        }

        if (a_event->QReleased()) {
            g_fired = false;
            g_awaitingFreshPress = false;
            return;
        }

        if (a_event->QJustPressed()) {
            g_awaitingFreshPress = false;
        }

        if (g_awaitingFreshPress) {
            return;
        }

        if (!g_fired && a_event->QHeldDown(kHoldSeconds)) {
            g_fired = true;
            if (g_onHold) {
                g_onHold();
            }
        }
    }

    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& event,
        RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
    {
        if (event.opening && IsSuppressed()) {
            g_fired = false;
            g_awaitingFreshPress = true;
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

} // namespace

bool Install(std::function<void()> a_onHold)
{
    static bool installed{ false };

    g_onHold = std::move(a_onHold);
    if (installed) {
        return true;
    }

    auto* menuControls = RE::MenuControls::GetSingleton();
    auto* ui = RE::UI::GetSingleton();
    if (!menuControls || !ui) {
        spdlog::error("camp hotkey: input/UI unavailable; hold-detection NOT installed");
        return false;
    }

    fusionframework::input::Register(HoldWatch::GetSingleton());
    ui->GetEventSource<RE::MenuOpenCloseEvent>()->RegisterSink(HoldWatch::GetSingleton());

    installed = true;
    spdlog::info("camp hotkey: hold-detection installed");
    return true;
}

} // namespace b21tfa::hotkey
