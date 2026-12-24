#pragma once
#include <string_view>

namespace b21tfa::lunchboxes {
enum class AnimationAction { None, Begin, Consume, Finish };

constexpr AnimationAction ActionForEvent(std::string_view event, bool player,
    bool pendingLunchbox, bool lunchboxIdle, bool consumed)
{
    if (!player) return AnimationAction::None;
    if (lunchboxIdle && event == "AnimObjLoad") return AnimationAction::Begin;
    if (!consumed && (pendingLunchbox || lunchboxIdle) &&
        (event == "UseLunchBox" || event == "UseLunchbox" || event == "UseItemAnimComplete"))
        return AnimationAction::Consume;
    if (lunchboxIdle && event == "AnimObjUnequip") return AnimationAction::Finish;
    return AnimationAction::None;
}
}
