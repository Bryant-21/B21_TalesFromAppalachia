#pragma once

// Death, respawn and revive are B21_Respawn's (fusionframework/contracts/B21Respawn.h). Tales registers its FO76
// extras there: raid deaths, the Mysterious Savior, Power Armor Reboot, public events / Daily Ops / expeditions for
// the respawn mode and countdown, nuke zones, currency the bag keeps and the map's reputation rows. Without
// B21_Respawn the player dies as in Fallout 4.
namespace b21tfa::respawnhooks {
// kGameDataReady: finds the API and registers Tales' hooks.
void Install();
// B21_Respawn's player death hook is installed, so a death-preventing perk can rely on it.
bool DeathHookReady();
}
