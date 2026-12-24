#pragma once

#include <functional>
#include <cstdint>

namespace b21tfa::session {

// A confirmed camp site. x/y/z are world units.
//
// angleZ is DEGREES, not radians: B21_TFA_CampController.PlaceCampAtInWorld
// passes it to Papyrus
// ObjectReference.SetAngle, and Papyrus angles are degrees. The engine's own
// TESObjectREFR::SetAngleOnReference is radians, so the conversion happens inside this
// module rather than at the boundary.
struct Placement
{
    float x, y, z, angleZ;
    std::uint32_t worldspaceFormID;
};

// How far in front of the player the module sits, matching workshop build mode: the object
// is held out ahead of you and follows where you face, rather than being aimed at.
inline constexpr float kPlaceDistance = 400.0F;

// Registers the input handler and the load-game watcher. a_onConfirm fires once per
// confirmed placement, and only for a placement that passed every validity rule. Idempotent;
// repeat calls just replace the callback.
bool Install(std::function<void(Placement)> a_onConfirm);

// Enters placement mode. No-op while already open.
void Open();

// Leaves placement mode without confirming, removing the preview and stopping hint reminders.
// Safe to call when closed.
void Close();

bool IsOpen();

} // namespace b21tfa::session
