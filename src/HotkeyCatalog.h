#pragma once
#include <cstdint>
#include <string>
#include <string_view>

#include <span>

namespace RE { class ButtonEvent; }
namespace Scaleform::GFx { class Movie; class Value; }

namespace b21tfa::hotkeys {
inline constexpr auto kProvider = "B21_TalesFromAppalachia";

// Every Tales key, each action as `<id>` (keyboard default) and `<id>Pad` (controller default), on Fusion's Keybindings page.
void Register();
// The event is the key bound to exactly this id.
bool Is(const RE::ButtonEvent& event, std::string_view id);
// The event is `id`'s key or `<id>Pad`'s.
bool Matches(const RE::ButtonEvent& event, std::string_view id);
// The player's key for `id` as a hotkey code; 0 is unbound.
int Key(std::string_view id);
// `id`'s key as RE::BS_BUTTON_CODE for Fusion HUD hints: a keyboard key's virtual key, a gamepad button's mask with the
// gamepad flag; 0 when unbound or a mouse button.
std::uint32_t ButtonCode(std::string_view id);
// `id`'s key for a hint ("Z"); empty when unbound.
std::string Name(std::string_view id);
// A FO76 menu hint built with the default keys `pc` / `xenon` that shows Tales hotkey `id` and `<id>Pad`.
struct HintKey {
    const char* pc;
    const char* xenon;
    const char* id;
};
// Hands the player's keys to a converted FO76 menu's B21SetKeys; a movie converted before it keeps its letters.
void SendHintKeys(Scaleform::GFx::Movie& movie, Scaleform::GFx::Value& root, std::span<const HintKey> keys);
// The key of `id` or `<id>Pad` that a hint should show: the controller's while one is connected and it is bound.
std::string HintName(std::string_view id);
}
