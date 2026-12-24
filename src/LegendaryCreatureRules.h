#pragma once

#include <algorithm>
#include <array>
#include <cstddef>

// Who turns legendary in Appalachia and with how many stars.
namespace b21tfa::legendarycreatures {

struct Candidate {
    bool appalachia{};  // stands in a place of the converted plugin
    bool fo76Creature{};
    bool ability{};     // its race carries FO76's legendary ability
    bool enemy{};
    bool excluded{};
};

// The converted ability is on 74 races and leaves out Scorched, mole miners and many more; every enemy may roll here.
inline bool MayTurnLegendary(const Candidate& who)
{
    return !who.excluded && (who.appalachia || who.fo76Creature) && (who.ability || who.enemy);
}

// The chances are the converted globals' values, so an FO76 balance change arrives with the next conversion.
struct Chances {
    float minimumLevel{};
    std::array<float, 5> byLevel{};  // percent, from levels 0, 11, 21, 31 and 41
    float location{};                // percent, outside a blast zone
};

// The two die rolls (1-100) an actor keeps for life, and where it stands now.
struct Spawn {
    int level{};
    float levelRoll{};
    float locationRoll{};
    bool inBlastZone{};
};

inline constexpr std::array kLevelBands{0, 11, 21, 31, 41};

inline bool TurnsLegendary(const Chances& chances, const Spawn& spawn)
{
    if (spawn.levelRoll <= 0 || static_cast<float>(spawn.level) < chances.minimumLevel) return false;
    if (!spawn.inBlastZone && spawn.locationRoll > chances.location) return false;
    for (std::size_t band = 0; band < kLevelBands.size(); ++band)
        if (spawn.level >= kLevelBands[band] && spawn.levelRoll <= chances.byLevel[band]) return true;
    return false;
}

// Chance (0-1) of at least 2, 3 and 4 stars.
using StarChances = std::array<float, 3>;

// `roll` is in [0,1). 0 stars when it misses `one`, which is 1 for an enemy that is legendary already.
inline int Stars(float one, const StarChances& more, float roll)
{
    for (std::size_t i = more.size(); i-- > 0;)
        if (roll < more[i]) return static_cast<int>(i) + 2;
    return roll < one ? 1 : 0;
}

struct StarTable {
    StarChances from20{};
    StarChances from30{};
    StarChances from40{};
};

inline int Stars(const StarTable& table, int level, float roll)
{
    const StarChances none{};
    return Stars(1.0F, level >= 40 ? table.from40 : level >= 30 ? table.from30 : level >= 20 ? table.from20 : none, roll);
}

}
