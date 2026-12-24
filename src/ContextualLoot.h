#pragma once

#include <cstdint>
#include <vector>

namespace RE { class TESForm; }

namespace b21tfa::contextual_loot {
struct DailyOpsRewards {
    std::vector<RE::TESForm*> forms;
    std::vector<std::int32_t> counts;
    // 0-2 are the Initiate, Operator and Elder unlock rows; 3 is the general reward list.
    std::vector<std::int32_t> rows;
    std::int32_t xp{};
};

bool Install();
// Empty when the catalog is unavailable; the caller keeps its own fallback.
DailyOpsRewards RollDailyOpsRewards(std::uint8_t prior, std::uint8_t rank, bool doubleMutation);
}
