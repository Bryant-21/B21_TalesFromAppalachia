#include "pch.h"
#include "FormLookup.h"

#include "ScorchbeastGroundMode.h"
#include "GameIDs.h"

#include <RE/T/TaskQueueInterface.h>

#include <variant>

namespace b21tfa::groundmode {

namespace {

// FO4 RACE `Flies` (RACE_DATA.flags bit 7) does not stop a creature walking — it selects
// the engine's flying-creature combat controller, which holds standoff and never closes,
// so the race's own Melee_* attack rows are unreachable. B21_ScorchBeastRaceGround is a
// generated twin of the FO76 race with that one bit cleared; pointing the actor at it is
// what lets the beast chase.
constexpr std::uint32_t kFlyingRaceID = 0x019D95;
constexpr const char*   kFlyingRacePlugin = "SeventySix.esm";
constexpr std::uint32_t kGroundRaceID = 0x000900;
constexpr const char*   kGroundRacePlugin = "B21_TalesFromAppalachia.esm";

// Namespaced, exactly as the .psc declares it — the VM matches on the full object name.
constexpr std::string_view kScriptName = "B21:B21_TFA_ScorchbeastNative";

RE::TESRace* LookupRace(std::uint32_t a_id, const char* a_plugin)
{
    auto* handler = RE::TESDataHandler::GetSingleton();
    return handler ? b21tfa::forms::LookupForm<RE::TESRace>(a_id, a_plugin) : nullptr;
}

// Writes Actor::race directly rather than calling SetRace, which reloads the actor's 3D
// (an ARMA only renders for races in its own race list, so the mesh blanks), tears down
// the ActiveMagicEffect driving this very script, and drops the beast out of combat. The
// pointer write takes effect immediately because every Flies consumer re-reads the race.
bool SetGroundMode(std::monostate, RE::Actor* a_actor, bool a_ground)
{
    if (!a_actor) {
        return false;
    }

    auto* flying = LookupRace(kFlyingRaceID, kFlyingRacePlugin);
    auto* ground = LookupRace(kGroundRaceID, kGroundRacePlugin);
    if (!flying || !ground) {
        spdlog::error(
            "SetGroundMode: race lookup failed (flying={} ground={}) — is {} enabled?",
            flying != nullptr, ground != nullptr, kGroundRacePlugin);
        return false;
    }

    // Anything not already on one of the two is not ours to repoint — a caller that got
    // the wrong actor should fail loudly here rather than rewrite a bystander's race.
    if (a_actor->race != flying && a_actor->race != ground) {
        spdlog::warn("SetGroundMode: actor {:08X} is not a scorchbeast", a_actor->GetFormID());
        return false;
    }

    if (a_ground && a_actor->flyState != 0) {
        auto* queue = RE::TaskQueueInterface::GetSingleton();
        if (queue) {
            // Match FlightLandHandler: the queued engine operation also updates the controller.
            using func_t = void (*)(RE::TaskQueueInterface*, RE::Actor*, std::uint32_t);
            static REL::Relocation<func_t> queueFlyState{ ids::TaskQueueInterface::QueueActorSetFlyState };
            queueFlyState(queue, a_actor, 0);
        }
        return false;
    }

    auto* target = a_ground ? ground : flying;
    if (a_actor->race == target) {
        return true;
    }
    a_actor->race = target;
    spdlog::info("SetGroundMode: actor {:08X} -> {}", a_actor->GetFormID(), a_ground ? "ground" : "flying");
    return true;
}

bool RegisterFunctions(RE::BSScript::IVirtualMachine* a_vm)
{
    if (!a_vm) {
        return false;
    }
    a_vm->BindNativeMethod(kScriptName, "SetGroundMode", SetGroundMode);
    return true;
}

} // namespace

bool Install()
{
    auto* papyrus = F4SE::GetPapyrusInterface();
    return papyrus && papyrus->Register(RegisterFunctions);
}

} // namespace b21tfa::groundmode
