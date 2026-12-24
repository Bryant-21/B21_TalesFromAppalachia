#pragma once

#include <cstdint>

namespace b21tfa::infiltrator {

// FO4 LOCK_LEVEL: 0 Novice/Easy, 1 Advanced, 2 Expert, 3 Master; higher values need a key or terminal.
inline constexpr std::int32_t kMasterLock = 3;

// FO76's +3 Lockpick/Hacking skill reaches Master locks at every rank.
constexpr bool GrantsGate(std::uint8_t rank, std::int32_t lockLevel)
{
    return rank > 0 && lockLevel >= 0 && lockLevel <= kMasterLock;
}

// Rank N auto-unlocks skill 0..N-1 locks (source GetLockLevel < 25 * N).
constexpr bool AutoUnlocks(std::uint8_t rank, std::int32_t lockLevel)
{
    return GrantsGate(rank, lockLevel) && lockLevel < rank;
}

}
