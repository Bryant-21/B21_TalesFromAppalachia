#pragma once

#include "CampSession.h"

namespace b21tfa::papyrus {

// Calls B21:B21_TFA_CampController.PlaceCampAtInWorld with the worldspace captured at confirm.
// a_placement.angleZ is passed through unchanged: it is already degrees, which is what
// the Papyrus signature takes.
//
// No-op when the quest, its script instance, or the VM is missing - each cause is logged at
// most once per session, so a build without the controller quest records does not flood the
// log on every confirm.
void DispatchPlacement(session::Placement a_placement);

} // namespace b21tfa::papyrus
