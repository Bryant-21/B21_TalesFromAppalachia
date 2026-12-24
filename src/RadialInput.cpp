#include "pch.h"
#include "RadialInput.h"

#include <atomic>

namespace b21tfa::radialinput {
namespace {
using Value = Scaleform::GFx::Value;
using Input = void (*)(RE::MenuControls*, const RE::InputEvent*);
using CursorStick = void (*)(RE::BSInputEventUser*, const RE::ThumbstickEvent*);
Input originalInput{};
CursorStick originalCursorStick{};
std::atomic_int lastDevice{-1};

RE::IMenu* ActiveWheel()
{
    auto* ui = RE::UI::GetSingleton();
    if (!ui) return nullptr;
    for (auto i = ui->menuStack.size(); i > 0; --i) {
        auto* menu = ui->menuStack[i - 1].get();
        if (!menu || !menu->OnStack() || !menu->IsMenuDisplayEnabled()) continue;
        if (menu->menuName == "CursorMenu" || menu->menuName == "ButtonBarMenu") continue;
        if (menu->inputEventHandlingEnabled && menu->menuObj.IsObject() &&
            menu->menuName == "B21_TFAEmoteMenu" && menu->menuObj.HasMember("EmoteVersion")) return menu;
        if (menu->menuFlags.any(RE::UI_MENU_FLAGS::kModal, RE::UI_MENU_FLAGS::kPausesGame,
                RE::UI_MENU_FLAGS::kUsesMenuContext)) return nullptr;
    }
    return nullptr;
}

void Observe(const RE::InputEvent& event)
{
    if (const auto* button = event.As<RE::ButtonEvent>(); button && !button->disabled && button->QJustPressed()) {
        if (event.device == RE::INPUT_DEVICE::kGamepad) lastDevice = 1;
        else if (event.device == RE::INPUT_DEVICE::kKeyboard || event.device == RE::INPUT_DEVICE::kMouse) lastDevice = 0;
    } else if (const auto* mouse = event.As<RE::MouseMoveEvent>(); mouse && (mouse->mouseInputX || mouse->mouseInputY)) {
        lastDevice = 0;
    } else if (const auto* stick = event.As<RE::ThumbstickEvent>(); stick &&
        stick->xValue * stick->xValue + stick->yValue * stick->yValue >= 0.0625f) {
        lastDevice = 1;
    }
}

void HandleInput(RE::MenuControls* receiver, const RE::InputEvent* head)
{
    for (auto* event = head; event; event = event->next) {
        Observe(*event);
        auto* menu = ActiveWheel();
        if (!menu) continue;
        Prepare(*menu);
        const auto* stick = event->As<RE::ThumbstickEvent>();
        if (!stick || stick->idCode != RE::ThumbstickEvent::kRight ||
            event->handled == RE::InputEvent::HANDLED_RESULT::kStop) continue;
        Value args[]{Value(static_cast<double>(stick->xValue)), Value(static_cast<double>(-stick->yValue))};
        menu->menuObj.Invoke("PointAt", nullptr, args, 2);
        const_cast<RE::InputEvent*>(event)->handled = RE::InputEvent::HANDLED_RESULT::kStop;
    }
    originalInput(receiver, head);
}

void HandleCursorStick(RE::BSInputEventUser* cursor, const RE::ThumbstickEvent* event)
{
    // MenuCursor is a separate input receiver; consuming MenuControls' copy alone
    // cannot prevent it from turning the same stick movement into cursor hover.
    if (!ActiveWheel()) originalCursorStick(cursor, event);
}
}

void Prepare(RE::IMenu& menu, bool centerMouse)
{
    if (!menu.menuObj.IsObject()) return;
    Value current;
    const bool hasMode = menu.menuObj.GetMember("ControllerMode", &current) && current.IsBoolean();
    const auto device = lastDevice.load();
    const bool gamepad = device < 0 ? hasMode && current.GetBoolean() : device == 1;
    if (!hasMode || current.GetBoolean() != gamepad) {
        Value value(gamepad);
        menu.menuObj.Invoke("SetInputMode", nullptr, &value, 1);
    }
    const bool changed = menu.UsesCursor() == gamepad;
    menu.menuFlags.set(!gamepad, RE::UI_MENU_FLAGS::kUsesCursor);
    if (changed && menu.OnStack())
        if (auto* ui = RE::UI::GetSingleton()) ui->RefreshCursor();
    if (centerMouse && !gamepad)
        if (auto* cursor = RE::MenuCursor::GetSingleton()) cursor->CenterCursor();
}

bool Install()
{
    if (originalInput) return true;
    auto* controls = RE::MenuControls::GetSingleton();
    auto* cursor = RE::MenuCursor::GetSingleton();
    if (!controls || !cursor) return false;
    auto* cursorUser = static_cast<RE::BSInputEventUser*>(cursor);
    REL::Relocation<std::uintptr_t> cursorTable{*reinterpret_cast<std::uintptr_t*>(cursorUser)};
    originalCursorStick = reinterpret_cast<CursorStick>(cursorTable.write_vfunc(0x4, &HandleCursorStick));
    REL::Relocation<std::uintptr_t> inputTable{*reinterpret_cast<std::uintptr_t*>(controls)};
    originalInput = reinterpret_cast<Input>(inputTable.write_vfunc(0x0, &HandleInput));
    spdlog::info("radial input: emote wheel input routed");
    return true;
}
}
