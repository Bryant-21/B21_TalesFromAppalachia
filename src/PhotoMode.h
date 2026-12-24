#pragma once

#include <string_view>

namespace b21tfa::photomode {
bool Install();
void Reset();
void Open(bool exitAfterPhoto = false);
bool IsActive();
bool CanOpenFromPauseMenu(std::string_view menuName);
void OpenFromPauseMenu(std::string_view menuName);
bool OpenFromFusionUI();
}
