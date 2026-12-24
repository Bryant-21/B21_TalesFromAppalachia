#pragma once

namespace RE { class IMenu; }

namespace b21tfa::radialinput {
bool Install();
void Prepare(RE::IMenu& menu, bool centerMouse = false);
}
