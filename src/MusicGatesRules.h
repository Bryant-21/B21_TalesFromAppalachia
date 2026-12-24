#pragma once

#include <cstdint>
#include <optional>

namespace b21tfa::musicgates {
    enum class TrackRole : std::uint8_t
    {
        kBattleFallout76,
        kBattleFallout4,
        kDailyOps,
        kOutsideDailyOps,
    };

    // FO76's GetIsInDailyOps gate has no FO4 condition, so conversion drops it and the Daily Ops tracks
    // that FO76 also lists in its ordinary dungeon types become playable everywhere. Membership in the
    // Daily Ops dungeon type marks them wherever else they appear. Those dungeon types' other tracks
    // carry the opposite gate in FO76.
    [[nodiscard]] constexpr std::optional<TrackRole> ClassifyTrack(bool a_inBattleType, bool a_fromSeventySix,
        bool a_isDailyOpsTrack, bool a_sharesTypeWithDailyOps) noexcept
    {
        if (a_isDailyOpsTrack) {
            return TrackRole::kDailyOps;
        }
        if (a_inBattleType) {
            return a_fromSeventySix ? TrackRole::kBattleFallout76 : TrackRole::kBattleFallout4;
        }
        if (a_sharesTypeWithDailyOps) {
            return TrackRole::kOutsideDailyOps;
        }
        return std::nullopt;
    }

    [[nodiscard]] constexpr bool InFallout76World(bool a_exterior, bool a_cellFromSeventySix,
        bool a_worldspaceFromSeventySix) noexcept
    {
        return a_exterior ? a_worldspaceFromSeventySix : a_cellFromSeventySix;
    }

    // FO4 plays one battle music type everywhere and BACUP merges FO76's combat tracks into it. Each
    // world keeps its own tracks. FO76 tracks pick by the enemy's music keyword, so in Appalachia the
    // FO4 tracks stand in only when no FO76 track fits the enemy, and a fight is never silent.
    template <class AnyFallout76BattleTrackPlayable>
    [[nodiscard]] bool TrackAllowed(TrackRole a_role, bool a_inFallout76World, bool a_dailyOpActive,
        AnyFallout76BattleTrackPlayable&& a_anyFallout76BattleTrackPlayable)
    {
        switch (a_role) {
        case TrackRole::kBattleFallout76:
            return a_inFallout76World;
        case TrackRole::kBattleFallout4:
            return !a_inFallout76World || !a_anyFallout76BattleTrackPlayable();
        case TrackRole::kDailyOps:
            return a_dailyOpActive;
        case TrackRole::kOutsideDailyOps:
            return !a_dailyOpActive;
        }
        return true;
    }
}
