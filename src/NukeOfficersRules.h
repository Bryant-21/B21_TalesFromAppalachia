#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <random>
#include <span>
#include <vector>

// Fallback for the nuke-code officer hunt. The normal path is BACUP's Nuke_MasterScript sending
// Nuke_CodesStartQuest so the Story Manager starts Nuke_Codes (3DA647) and fills its eight random
// LocationEdgeMarker slots. Tales steps in only when that quest stays stopped or a slot stays without
// an officer.
namespace b21tfa::nukeofficers {

inline constexpr std::size_t kSlots = 8;

struct Settings {
    bool enabled{true};
    int checksBeforeFallback{3};  // minute-long checks the normal path gets first; 0 = step in at once
};

struct Location {
    std::uint32_t id{};
    std::vector<std::uint32_t> lineage;  // itself, then each parent location up to the root
    bool settlement{};
    std::vector<std::uint32_t> edgeMarkers;
};

struct PoolRules {
    std::uint32_t root{};                 // AppalachiaLocation
    std::vector<std::uint32_t> excluded;  // silo interiors, Whitespring bunker, Forest Floodlands
};

// The ScorchedSpawnLocation aliases' conditions.
inline bool Eligible(const Location& location, const PoolRules& rules)
{
    if (location.settlement || location.edgeMarkers.empty()) return false;
    const auto inLineage = [&](std::uint32_t id) { return std::ranges::find(location.lineage, id) != location.lineage.end(); };
    return inLineage(rules.root) && std::ranges::none_of(rules.excluded, inLineage);
}

struct SlotView {
    bool officer{};       // the slot's officer alias holds an actor
    bool usableMarker{};  // its spawn-point alias holds a real reference PlaceActorAtMe can use
};

struct Observation {
    bool huntRequested{};  // Nuke_Master is running, so the code hunt has been asked for
    bool questRunning{};
    std::array<SlotView, kSlots> slots{};
};

enum class Action { None, ForceStart, RepairSlots };

struct Tracker {
    int questMisses{};
    int slotMisses{};
};

inline Action Step(Tracker& tracker, const Settings& settings, const Observation& seen)
{
    const int patience = std::max(settings.checksBeforeFallback, 0);
    if (!settings.enabled || !seen.huntRequested) {
        tracker = {};
        return Action::None;
    }
    if (!seen.questRunning) {
        tracker.slotMisses = 0;
        if (++tracker.questMisses <= patience) return Action::None;
        tracker.questMisses = 0;
        return Action::ForceStart;
    }
    tracker.questMisses = 0;
    if (std::ranges::all_of(seen.slots, &SlotView::officer)) {
        tracker.slotMisses = 0;
        return Action::None;
    }
    if (++tracker.slotMisses <= patience) return Action::None;
    tracker.slotMisses = 0;
    return Action::RepairSlots;
}

inline bool NeedsMarker(const SlotView& slot) { return !slot.officer && !slot.usableMarker; }

// Distinct pool indices for `count` slots, never one of `taken` (locations other slots already hold).
template <class Rng>
std::vector<std::size_t> PickLocations(std::size_t poolSize, std::span<const std::size_t> taken, std::size_t count, Rng& rng)
{
    std::vector<std::size_t> free;
    for (std::size_t i = 0; i < poolSize; ++i)
        if (std::ranges::find(taken, i) == taken.end()) free.push_back(i);
    count = std::min(count, free.size());
    for (std::size_t i = 0; i < count; ++i) {
        std::uniform_int_distribution<std::size_t> pick(i, free.size() - 1);
        std::swap(free[i], free[pick(rng)]);
    }
    free.resize(count);
    return free;
}

}  // namespace b21tfa::nukeofficers
