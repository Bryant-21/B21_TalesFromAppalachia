#pragma once

// Form-list, leveled-list and faction edits Tales once wrote into every save from startup quests, now applied in
// memory: form and leveled lists at data load, faction reactions after every load.
namespace b21tfa::dataappends {
void Install();
void OnGameLoaded();
}
