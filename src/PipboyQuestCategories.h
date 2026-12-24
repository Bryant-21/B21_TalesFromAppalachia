#pragma once

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace b21tfa::pipboyquests {
void Load();
std::vector<std::pair<std::uint32_t, std::uint32_t>> Snapshot();
// The category of a converted quest or roster event; none for any other quest.
std::optional<std::uint32_t> Claimed(std::uint32_t formID);
std::uint32_t Category(std::uint32_t formID, std::int8_t questType);
}
