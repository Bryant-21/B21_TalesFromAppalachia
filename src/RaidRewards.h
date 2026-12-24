#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace RE {
class TESQuest;
}

namespace b21tfa::raid_rewards {
struct Row {
    std::string name;
    std::int32_t count{};
    std::uint32_t formID{};
};

// Queues the converted FO76 RAID REWARDS screen. Returns false when the request is invalid or a
// screen is already pending; the controller's OnRaidRewardsClosed() runs once the screen closes,
// including when the generated movie is missing.
bool Show(std::string title, std::vector<Row> items, int xp, int caps, int scrip);
void SetController(RE::TESQuest* quest);
void Install();
void BeforeLoad();
}
