#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <optional>
#include <vector>

namespace b21tfa::dailyops {

enum class Mode : std::uint8_t { Uplink, Decryption };
enum class Phase : std::uint8_t { Idle, Ready, Repeater, Activate, Defend, Hunt, Carrier, Report };

struct Rules {
    std::array<float, 3> rankSeconds{960, 720, 480};
    std::array<std::uint32_t, 3> kills{8, 10, 12};
    float uplinkOccupied = 150;
    float uplinkEmpty = 600;
    float lootingSeconds = 300;

    bool Valid() const
    {
        return std::all_of(rankSeconds.begin(), rankSeconds.end(), [](float n) { return std::isfinite(n) && n > 0; }) &&
            rankSeconds[0] > rankSeconds[1] && rankSeconds[1] > rankSeconds[2] &&
            std::all_of(kills.begin(), kills.end(), [](auto n) { return n > 0 && n <= 1000; }) &&
            std::isfinite(uplinkOccupied) && uplinkOccupied > 0 &&
            std::isfinite(uplinkEmpty) && uplinkEmpty >= uplinkOccupied &&
            std::isfinite(lootingSeconds) && lootingSeconds > 0;
    }
};

struct State {
    Mode mode = Mode::Uplink;
    Phase phase = Phase::Idle;
    std::uint32_t round = 0;
    std::uint32_t kills = 0;
    std::uint8_t activated = 0;
    std::uint8_t rank = 0;
    float elapsed = 0;
    float progress = 0;
    float lootRemaining = 0;

    std::vector<float> Encode() const
    {
        return {1, static_cast<float>(mode), static_cast<float>(phase), static_cast<float>(round),
            static_cast<float>(kills), static_cast<float>(activated), static_cast<float>(rank),
            elapsed, progress, lootRemaining};
    }

    static std::optional<State> Decode(const std::vector<float>& values)
    {
        if (values.size() != 10 || values[0] != 1 ||
            !std::all_of(values.begin(), values.end(), [](float n) { return std::isfinite(n) && n >= 0; })) return {};
        for (std::size_t i = 1; i <= 6; ++i) if (std::floor(values[i]) != values[i]) return {};
        if (values[1] > 1 || values[2] > 7 || values[3] > 3 || values[4] > 1000 || values[5] > 7 ||
            values[6] > 3 || values[8] > 1) return {};
        State result{static_cast<Mode>(values[1]), static_cast<Phase>(values[2]),
            static_cast<std::uint32_t>(values[3]), static_cast<std::uint32_t>(values[4]),
            static_cast<std::uint8_t>(values[5]), static_cast<std::uint8_t>(values[6]),
            values[7], values[8], values[9]};
        if (result.mode == Mode::Uplink && result.round > 2) return {};
        if (result.mode == Mode::Decryption && result.round == 3 &&
            result.phase != Phase::Activate && result.phase != Phase::Report) return {};
        if (result.phase != Phase::Report && result.rank != 0) return {};
        if ((result.phase == Phase::Idle || result.phase == Phase::Ready) && result.round != 0) return {};
        if (result.mode == Mode::Uplink) {
            if (result.activated != 0 || (result.phase == Phase::Repeater && result.round != 0) ||
                ((result.phase == Phase::Activate || result.phase == Phase::Defend) && result.round >= 2) ||
                (result.phase >= Phase::Hunt && result.round != 2)) return {};
        } else if (result.phase == Phase::Repeater || result.phase == Phase::Defend ||
            static_cast<unsigned>(std::popcount(result.activated)) != result.round ||
            (result.phase == Phase::Report && result.round != 3)) return {};
        return result;
    }

    // Papyrus hands over an unset or `new Float[10]` snapshot before its first transition.
    static std::optional<State> Resume(const std::vector<float>& values)
    {
        if (std::all_of(values.begin(), values.end(), [](float n) { return n == 0; })) return State{};
        return Decode(values);
    }

    bool Begin(Mode next)
    {
        if (phase != Phase::Idle || (next != Mode::Uplink && next != Mode::Decryption)) return false;
        *this = {};
        mode = next;
        phase = Phase::Ready;
        return true;
    }

    bool Start()
    {
        if (phase != Phase::Ready) return false;
        phase = mode == Mode::Uplink ? Phase::Repeater : Phase::Hunt;
        return true;
    }

    bool Activate(std::uint32_t station)
    {
        if (mode == Mode::Uplink) {
            if (phase == Phase::Repeater && station == 0) { phase = Phase::Activate; return true; }
            if (phase != Phase::Activate || station != round + 1) return false;
            phase = Phase::Defend;
            progress = 0;
            return true;
        }
        if (phase != Phase::Activate || station >= 3 || (activated & (1U << station))) return false;
        activated |= static_cast<std::uint8_t>(1U << station);
        if (++round < 3) {
            phase = Phase::Hunt;
            kills = 0;
        }
        return true;
    }

    bool CanActivate(std::uint32_t station) const
    {
        auto next = *this;
        return next.Activate(station);
    }

    bool Kill(bool carrier, const Rules& rules)
    {
        if (!rules.Valid()) return false;
        if (phase == Phase::Carrier && carrier) {
            if (mode == Mode::Decryption) phase = Phase::Activate;
            else Complete(rules);
            return true;
        }
        if (phase != Phase::Hunt || carrier) return false;
        if (mode == Mode::Decryption && round >= rules.kills.size()) return false;
        const auto required = mode == Mode::Uplink ? rules.kills[0] : rules.kills[round];
        if (++kills >= required) phase = Phase::Carrier;
        return true;
    }

    void Tick(float seconds, bool occupied, bool paused, const Rules& rules)
    {
        if (paused || !std::isfinite(seconds) || seconds <= 0 || !rules.Valid()) return;
        if (phase == Phase::Report) { lootRemaining = std::max(0.0F, lootRemaining - seconds); return; }
        if (phase == Phase::Idle || phase == Phase::Ready) return;
        if (!std::isfinite(elapsed + seconds)) return;
        elapsed += seconds;
        if (phase == Phase::Defend) {
            progress = std::min(1.0F, progress + seconds / (occupied ? rules.uplinkOccupied : rules.uplinkEmpty));
            if (progress >= 1) {
                ++round;
                phase = round == 2 ? Phase::Hunt : Phase::Activate;
                kills = 0;
            }
        }
    }

    bool Complete(const Rules& rules)
    {
        if (!rules.Valid() || !((mode == Mode::Uplink && phase == Phase::Carrier) ||
                (mode == Mode::Decryption && phase == Phase::Activate && round == 3))) return false;
        phase = Phase::Report;
        rank = 0;
        for (std::uint8_t i = 0; i < rules.rankSeconds.size(); ++i)
            if (elapsed <= rules.rankSeconds[i]) rank = i + 1;
        lootRemaining = rules.lootingSeconds;
        return true;
    }
};

struct DailyClaims {
    static constexpr std::int64_t unixEpoch = 1577836800; // 2020-01-01 keeps saved Papyrus integers clear of the 2038 limit.
    static constexpr std::int64_t cooldownSeconds = 22 * 60 * 60;
    std::array<std::int64_t, 3> readyAt{};

    std::uint8_t CoolingTiers(std::int64_t now) const
    {
        std::uint8_t tiers = 0;
        for (std::size_t i = 0; i < readyAt.size(); ++i)
            if (readyAt[i] > now) tiers |= 1U << i;
        return tiers;
    }

    std::uint8_t Claim(std::int64_t now, std::uint8_t rank)
    {
        if (now < 0 || rank > 3) return 0;
        const auto fresh = static_cast<std::uint8_t>(((1U << rank) - 1) & ~CoolingTiers(now));
        for (std::size_t i = 0; i < readyAt.size(); ++i)
            if (fresh & (1U << i)) readyAt[i] = now + cooldownSeconds;
        return fresh;
    }

    static DailyClaims FromLegacy(std::int64_t now, std::int32_t previousDay, std::uint8_t tiers)
    {
        DailyClaims claims;
        const auto day = (now + unixEpoch - 17 * 60 * 60) / (24 * 60 * 60);
        // Old saves lack the claim time. Recent claims get one conservative cooldown on upgrade.
        if (previousDay >= day - 1)
            for (std::size_t i = 0; i < claims.readyAt.size(); ++i)
                if (tiers & (1U << i)) claims.readyAt[i] = now + cooldownSeconds;
        return claims;
    }
};

}
