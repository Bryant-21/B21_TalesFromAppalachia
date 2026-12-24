#pragma once

// The FO76 data Tales feeds Fusion HUD's workshop menu as a provider (HudProvider/WorkshopHud.cpp) and the hooks it
// needs. Fusion HUD owns RECENT and blueprints; Tales' old co-save records TFCH and TFCB are retired.
namespace b21tfa::campbuildmenu {
void Install();
}
