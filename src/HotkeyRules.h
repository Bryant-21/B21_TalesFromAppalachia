#pragma once
// Fusion hotkey codes (fusionui/Keybindings.h): keyboard = Win32 virtual key, mouse 256..265, gamepad 266..281.
#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>

namespace b21tfa::hotkeys {

enum Device { kKeyboard = 0, kMouse = 1, kGamepad = 2 };
inline constexpr std::array<unsigned, 16> kPadMasks{1, 2, 4, 8, 16, 32, 64, 128, 256, 512, 4096, 8192, 16384, 32768, 9, 10};

// A ButtonEvent's device and idCode as a hotkey code; 0 when it has none.
constexpr int Code(int device, unsigned idCode)
{
    switch (device) {
    case kKeyboard: return idCode < 256 ? static_cast<int>(idCode) : 0;
    case kMouse: return idCode < 8 ? 256 + static_cast<int>(idCode) : idCode == 0x800 ? 264 : idCode == 0x900 ? 265 : 0;
    case kGamepad: {
        const auto found = std::ranges::find(kPadMasks, idCode & 0xFFFF);
        return found == kPadMasks.end() ? 0 : 266 + static_cast<int>(std::distance(kPadMasks.begin(), found));
    }
    default: return 0;
    }
}

// The gamepad button mask (RE::BS_BUTTON_CODE without its gamepad flag) for a hotkey code; 0 for other devices.
constexpr unsigned PadMask(int code) { return code >= 266 && code <= 281 ? kPadMasks[code - 266] : 0; }

// A default of plain Ctrl, Alt or Shift takes either side's key, as Tales' fixed keys always did.
constexpr bool SameKey(int key, int code)
{
    if (key == code) return true;
    switch (key) {
    case 0x10: return code == 0xA0 || code == 0xA1;
    case 0x11: return code == 0xA2 || code == 0xA3;
    case 0x12: return code == 0xA4 || code == 0xA5;
    default: return false;
    }
}

// `modifiers` and `heldModifiers` are Shift 1 | Ctrl 2 | Alt 4; a key with no modifiers ignores the held ones.
constexpr bool Matches(int key, int modifiers, int device, unsigned idCode, int heldModifiers)
{
    if (!key) return false;
    const int code = Code(device, idCode);
    return code && SameKey(key, code) && (device != kKeyboard || !modifiers || modifiers == heldModifiers);
}

// FO76 button hint glyph names for a gamepad hotkey code: {Xenon, PSN}; empty for anything else.
struct PadGlyph {
    const char* xenon;
    const char* psn;
};
constexpr PadGlyph PadGlyphs(int code)
{
    constexpr PadGlyph glyphs[]{{"_DPad_Up", "_DPad_Up"}, {"_DPad_Down", "_DPad_Down"}, {"_DPad_Left", "_DPad_Left"},
        {"_DPad_Right", "_DPad_Right"}, {"Xenon_Start", "PSN_Start"}, {"Xenon_Select", "PSN_Select"}, {"Xenon_L3", "PSN_L3"},
        {"Xenon_R3", "PSN_R3"}, {"Xenon_L1", "PSN_L1"}, {"Xenon_R1", "PSN_R1"}, {"Xenon_A", "PSN_A"}, {"Xenon_B", "PSN_B"},
        {"Xenon_X", "PSN_X"}, {"Xenon_Y", "PSN_Y"}, {"Xenon_L2", "PSN_L2"}, {"Xenon_R2", "PSN_R2"}};
    return code >= 266 && code <= 281 ? glyphs[code - 266] : PadGlyph{"", ""};
}

// A gamepad hotkey code as Fusion's FUSIONUI_PAD_* glyph; -1 for any other code.
constexpr int FusionPad(int code)
{
    constexpr int pads[]{12, 13, 14, 15, 9, 8, 10, 11, 4, 5, 0, 1, 2, 3, 6, 7};
    return code >= 266 && code <= 281 ? pads[code - 266] : -1;
}

// Before 3.0.0 four Tales keys lived in the Tales TOML [Controls]; they move to FusionUI.toml [Hotkeys] once.
struct LegacyKey {
    const char* option;  // the old Tales TOML key
    const char* id;      // the hotkey it becomes
    int fallback;        // that hotkey's default
};
inline constexpr LegacyKey kLegacyKeys[]{{"sWaterKey", "Water", 'R'}, {"sPhotoModeKey", "PhotoMode", 0}, {"sEmoteKey", "Emote", 'G'},
                                         {"iEmoteGamepad", "EmotePad", 0}};

// A "<vk>,0" string's virtual key; 0 for unbound or anything unreadable, as the old settings read it.
inline int ParseKey(std::string_view value)
{
    const auto comma = value.find(',');
    const auto number = value.substr(0, comma);
    int key{};
    const auto [end, error] = std::from_chars(number.data(), number.data() + number.size(), key);
    if (error != std::errc{} || end != number.data() + number.size() || key < 0 || key > 255 ||
        (comma != std::string_view::npos && value.substr(comma + 1) != "0")) return 0;
    return key;
}

// The old value as a hotkey code: a "<vk>,0" string, or for iEmoteGamepad the engine's gamepad code as text.
inline int LegacyCode(const LegacyKey& key, std::string_view value)
{
    if (key.option[0] != 'i') return ParseKey(value);
    unsigned mask{};
    std::from_chars(value.data(), value.data() + value.size(), mask);
    return Code(kGamepad, mask);
}

// The FusionUI.toml value ("<code>,0") for a key the player changed; nothing when it is the default.
inline std::optional<std::string> LegacyHotkey(const LegacyKey& key, std::string_view value)
{
    const int code = LegacyCode(key, value);
    if (code == key.fallback) return std::nullopt;
    return std::format("{},0", code);
}

}
