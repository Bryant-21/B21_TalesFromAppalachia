#pragma once

namespace b21tfa::alternatestart {
void Install();
void BeforeLoad();
void AfterLoad();
bool PrepareCharacterPresets();
bool WantsFO76Start();
bool IsCreatingCharacter();
bool RegisterPapyrus();
}
