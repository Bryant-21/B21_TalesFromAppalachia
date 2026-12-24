#pragma once

#include <string_view>

namespace b21tfa::perkcrafting {
bool Install();
bool SupportsCard(std::string_view card);
void Refresh();
void BeforeLoad();
}
