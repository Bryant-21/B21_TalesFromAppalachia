#pragma once

#include "DailyOpsState.h"

namespace b21tfa::dailyops {
inline std::vector<std::uint32_t> RadioCues(const State& before, const State& after)
{
    if (before.mode != after.mode || (before.phase == after.phase && before.round == after.round)) return {};
    if (after.mode == Mode::Uplink) {
        switch (after.phase) {
        case Phase::Repeater: return {0x5D0817, 0x5CC195};
        case Phase::Activate: return {after.round == 0 ? 0x5D0816U : 0x5D0814U};
        case Phase::Defend: return {after.round == 0 ? 0x5D0815U : 0x5D0813U};
        case Phase::Hunt: return {0x5D0812};
        case Phase::Carrier: return {0x5D0810};
        case Phase::Report: return {0x5D080F};
        default: return {};
        }
    }
    switch (after.phase) {
    case Phase::Hunt:
        if (after.round == 0) return {0x5FA201, 0x5FA1FD, 0x5FA205};
        return {after.round == 1 ? 0x5FA1FBU : 0x5FA1FCU};
    case Phase::Carrier: return {std::array{0x5FA202U, 0x5FA1FFU, 0x5FA200U}[after.round]};
    case Phase::Activate: return {std::array{0x5FA1FEU, 0x5FA204U, 0x5FA203U}[after.round]};
    case Phase::Report: return {0x5FA1FA};
    default: return {};
    }
}
}
