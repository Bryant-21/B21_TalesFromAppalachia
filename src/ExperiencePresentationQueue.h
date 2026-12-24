#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <optional>

namespace b21tfa::experience {
struct Change {
    std::uint32_t startLevel{};
    std::uint32_t endLevel{};
    float initialXP{};
    float addedXP{};
    float percentStart{};
    float percentEnd{};
    std::uint32_t sequence{};
    bool synced{};
    bool levelEventObserved{};
};

class PresentationQueue {
public:
    template <class RequiredXP>
    bool Push(std::uint32_t playerLevel, float initialXP, float addedXP, bool synced, RequiredXP requiredXP)
    {
        if (!playerLevel || !std::isfinite(initialXP) || !std::isfinite(addedXP) || addedXP <= 0.0F) return false;
        Change change{playerLevel, playerLevel, initialXP, addedXP, 0.0F, 0.0F, 0, synced};
        const auto finalXP = initialXP + addedXP;
        if (!std::isfinite(finalXP)) return false;
        auto lower = requiredXP(change.startLevel);
        auto upper = requiredXP(change.startLevel + 1);
        if (!ValidThresholds(lower, upper)) return false;
        change.percentStart = Percent(initialXP, lower, upper);
        while (change.endLevel < 100000) {
            const auto next = requiredXP(change.endLevel + 1);
            if (!std::isfinite(next) || finalXP < next) break;
            const auto after = requiredXP(change.endLevel + 2);
            if (!ValidThresholds(next, after)) break;
            ++change.endLevel;
            lower = next;
            upper = after;
        }
        change.percentEnd = Percent(finalXP, lower, upper);
        change.levelEventObserved = observedLevel_ >= change.endLevel && change.endLevel > change.startLevel;
        pending_.push_back(change);
        return true;
    }

    void ObserveLevel(std::uint32_t level)
    {
        observedLevel_ = std::max(observedLevel_, level);
        if (active_ && active_->endLevel > active_->startLevel && level >= active_->endLevel)
            active_->levelEventObserved = true;
        for (auto& change : pending_)
            if (change.endLevel > change.startLevel && level >= change.endLevel) change.levelEventObserved = true;
    }

    std::optional<Change> Current(bool gameplay)
    {
        if (!active_ && gameplay && !pending_.empty()) {
            active_ = pending_.front();
            pending_.pop_front();
            active_->sequence = ++sequence_;
        }
        return active_;
    }

    bool Complete(std::uint32_t sequence)
    {
        if (!active_ || active_->sequence != sequence) return false;
        active_.reset();
        return true;
    }

    void Clear()
    {
        pending_.clear();
        active_.reset();
        observedLevel_ = 0;
    }

    bool Empty() const { return pending_.empty() && !active_; }

private:
    static bool ValidThresholds(float lower, float upper)
    {
        return std::isfinite(lower) && std::isfinite(upper) && upper > lower;
    }

    static float Percent(float value, float lower, float upper)
    {
        const auto range = upper - lower;
        if (!std::isfinite(range) || range <= 0.0F) return 0.0F;
        return std::clamp((value - lower) / range, 0.0F, 1.0F);
    }

    std::deque<Change> pending_;
    std::optional<Change> active_;
    std::uint32_t observedLevel_{};
    std::uint32_t sequence_{};
};
}
