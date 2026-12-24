#include "pch.h"
#include "CampPlacementHints.h"
#include "PlacementPrompts.h"
#include "UiText.h"

#include "fusionui/FusionUI.h"

#include <array>
#include <initializer_list>

namespace b21tfa::placementhints {

bool GamepadPrompts()
{
    using fusionui::Device;
    const auto* controls = RE::ControlMap::GetSingleton();
    return fusionui::PromptDevice(controls && controls->ignoreKeyboardMouse ? Device::Gamepad : Device::KeyboardMouse) ==
        Device::Gamepad;
}

std::string Binding(std::initializer_list<std::string_view> a_events, const char* a_fallback)
{
    auto* controls = RE::ControlMap::GetSingleton();
    auto* devices = RE::BSInputDeviceManager::GetSingleton();
    if (!controls || !devices) {
        return a_fallback;
    }

    const std::array keyboardMouse{ RE::INPUT_DEVICE::kKeyboard, RE::INPUT_DEVICE::kMouse };
    const std::array gamepad{ RE::INPUT_DEVICE::kGamepad, RE::INPUT_DEVICE::kGamepad };
    for (const auto event : a_events) {
        for (const auto deviceID : GamepadPrompts() ? gamepad : keyboardMouse) {
            const auto key = controls->GetMappedKey(
                event, deviceID, RE::UserEvents::INPUT_CONTEXT_ID::kWorkshop);
            auto* device = devices->devices[std::to_underlying(deviceID)];
            if (!device || key == RE::ControlMap::kInvalid || key == UINT32_MAX) {
                continue;
            }
            if (deviceID == RE::INPUT_DEVICE::kGamepad) {
                const auto code = static_cast<RE::BS_BUTTON_CODE>(key | std::to_underlying(RE::BS_BUTTON_CODE::kGamepad));
                switch (code) {
                case RE::BS_BUTTON_CODE::kAButton: return "Xenon_A";
                case RE::BS_BUTTON_CODE::kBButton: return "Xenon_B";
                case RE::BS_BUTTON_CODE::kXButton: return "Xenon_X";
                case RE::BS_BUTTON_CODE::kYButton: return "Xenon_Y";
                case RE::BS_BUTTON_CODE::kLTrigger: return "Xenon_L2";
                case RE::BS_BUTTON_CODE::kRTrigger: return "Xenon_R2";
                case RE::BS_BUTTON_CODE::kLShoulder: return "Xenon_L1";
                case RE::BS_BUTTON_CODE::kRShoulder: return "Xenon_R1";
                case RE::BS_BUTTON_CODE::kLStick: return "Xenon_L3";
                case RE::BS_BUTTON_CODE::kRStick: return "Xenon_R3";
                case RE::BS_BUTTON_CODE::kDPAD_Up: return "_DPad_Up";
                case RE::BS_BUTTON_CODE::kDPAD_Down: return "_DPad_Down";
                case RE::BS_BUTTON_CODE::kDPAD_Left: return "_DPad_Left";
                case RE::BS_BUTTON_CODE::kDPAD_Right: return "_DPad_Right";
                default: break;
                }
            }
            const auto button = device->deviceButtons.find(key);
            if (button != device->deviceButtons.end() && button->second &&
                !button->second->name.empty()) {
                return std::string{ button->second->name.c_str() };
            }
        }
    }
    return a_fallback;
}

std::vector<placementhud::Prompt> BasePrompts()
{
    return { { Binding({ "Accept", "Activate" }, i18n::Text("Activate/Accept").c_str()), i18n::Text("PLACE") },
             { std::format("{} / {}", Binding({ "LTrigger" }, i18n::Text("Aim").c_str()),
                           Binding({ "RTrigger" }, i18n::Text("Attack").c_str())),
               i18n::Text("ROTATE") },
             { std::format("{} / {}", Binding({ "ZoomIn" }, i18n::Text("Zoom in").c_str()),
                           Binding({ "ZoomOut" }, i18n::Text("Zoom out").c_str())),
               i18n::Text("DISTANCE") },
             { Binding({ "Cancel", "UIMenuCancel", "CloseMenu" }, i18n::Text("Cancel").c_str()), i18n::Text("CANCEL") } };
}

std::string PositionSubtitle() { return i18n::Text("Walk and look to position"); }

void Show()
{
    placementhud::Show("C.A.M.P.", PositionSubtitle(), BasePrompts());
}

} // namespace b21tfa::placementhints
