#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace b21tfa::photomode::sky {
inline constexpr std::string_view kTimeOfDay = "Time of Day", kWeather = "Weather";

bool Install();
// Empty when the row is unavailable: inside, or without the sky hour redirect for Time of Day.
std::vector<std::string> Options(std::string_view name);
bool Select(std::string_view name, unsigned index);
void End();
}
