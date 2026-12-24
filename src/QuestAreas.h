#pragma once
#include "QuestAreaGeometry.h"
#include <string>
#include <unordered_set>
#include <vector>

namespace b21tfa::areas {
struct Area {
    std::string id;
    std::uint32_t quest{}, objective{}, target{}, instance{}, handle{}, world{}, cell{};
    Point center;
    double radius{};
    bool hostile{}, inside{}, suppressPoint{};
    bool operator==(const Area&) const = default;
};
struct Frame {
    std::vector<Area> areas;
    // Target reference handles of tracked main quests; their in-world markers take FO76's main-quest art.
    std::unordered_set<std::uint32_t> mainQuestTargets;
    Point player;
    std::uint32_t world{}, cell{}, mapWorld{};
};
Frame Snapshot();
// Points the Pip-Boy map's quest markers at their area's centre; Fusion HUD draws the areas (provider mapAreas).
void InstallMarkerHooks();
// A world point and radius in the root map world of `world` (its map parent chain), or null.
RE::TESWorldSpace* ProjectToRoot(RE::TESWorldSpace* world, Point& point, double& radius);
}
