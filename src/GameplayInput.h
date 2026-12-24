#pragma once

namespace b21tfa::gameplayinput {
// Active menus may exempt their own capture when revalidating; other callers check before starting a session.
bool Available(const char* ownedMenu = nullptr, bool ownsCapture = false);
}
