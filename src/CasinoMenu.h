#pragma once

#include "fusionhud/HudOverlays.h"

#include <cstdint>
#include <optional>
#include <string>

namespace b21tfa::casino::menu {
struct Frame {
    std::uint64_t generation{}, revision{};
    std::uint32_t game{}, balance{}, possiblePayout{};
};
struct ResultFrame {
    std::uint64_t sequence{};
    std::uint32_t game{}, bet{}, payout{}, winningNumber{}, winningColor{};
};
using Action = void (*)(std::uint64_t, std::uint64_t, std::string, std::uint32_t, std::uint32_t);
void Register(Action action);
void Show();
void Hide();
void Publish(Frame frame);
void ShowResult(ResultFrame frame, bool hudWidget);
void HideResults();
// The result the native HUD shows now (widget for roulette and dice, fanfare for Derby and slots), aged
// while `gameplay`. UI thread (StatusHUD's paint).
struct HUDResult {
    std::optional<fusionui::screens::hud::CasinoResult> widget;
    std::optional<fusionui::screens::hud::CasinoFanfare> fanfare;
};
HUDResult AdvanceHUD(float delta, bool gameplay);
}
