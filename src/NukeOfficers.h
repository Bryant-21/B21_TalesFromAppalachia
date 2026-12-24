#pragma once

// Fallback for the nuke-code officer hunt: forces Nuke_Codes
// running and fills empty officer slots at Appalachia edge markers when the Story Manager path fails.
namespace b21tfa::nukeofficers {
void Install();
void BeforeLoad();
void OnGameLoaded();
bool RegisterPapyrus();
}
