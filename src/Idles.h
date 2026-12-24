#pragma once

#include "GameIDs.h"

// AIProcess::PlayIdle / StopCurrentIdle on Tales' own ids: CommonLib's AE ids for both call other functions.
namespace b21tfa::idles {
inline bool Play(RE::AIProcess& process, RE::Actor& actor, RE::TESIdleForm* idle)
{
    using Setup = bool (*)(RE::AIProcess*, RE::Actor&, RE::DEFAULT_OBJECT, RE::TESIdleForm*, bool, RE::TESObjectREFR*);
    static REL::Relocation<Setup> setup{ids::AIProcess::SetupSpecialIdle};
    return setup(&process, actor, RE::DEFAULT_OBJECT::kActionIdle, idle, true, nullptr);
}

inline void Stop(RE::AIProcess& process, RE::Actor* actor, bool instant, bool killFlavor)
{
    using StopIdle = void (*)(RE::AIProcess*, RE::Actor*, bool, bool);
    static REL::Relocation<StopIdle> stop{ids::AIProcess::StopCurrentIdle};
    stop(&process, actor, instant, killFlavor);
}
}
