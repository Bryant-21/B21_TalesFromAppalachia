#pragma once

#include <cstdint>
#include <vector>

// The companion team is B21_Teams' (fusionframework/contracts/B21Teams.h). Tales reads the roster through it and
// registers its FO76 extras: mutation/ghoul tags, its allies as members it manages, and the HUD rows' shared card
// and companion level. Without B21_Teams the team is empty.
namespace b21tfa::teams {
struct Member {
    std::uint32_t formID{};
    bool mutated{}, ghoul{};
};
// kGameDataReady: finds the API, registers Tales' hooks and its own player-update tick (perk cards, team perks).
void Install();
void BeforeLoad();
void OnGameLoaded();
bool RegisterPapyrus();
std::vector<Member> Members();
bool HasMembers();
bool IsMember(std::uint32_t formID);
// Call right before Tales moves the player (respawn, raid, Daily Ops) so the team catches up on arrival.
void ExpectArrival();
}
