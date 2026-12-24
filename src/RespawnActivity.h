#pragma once

namespace b21tfa::respawn {
bool InFO76Activity(RE::PlayerCharacter& player);
// The player is inside the destination of a running Daily Op.
bool InDailyOp(RE::PlayerCharacter& player);
// A Daily Op is between Ready and Report, wherever the player is.
bool DailyOpRunning();
}
