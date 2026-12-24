#pragma once

#include <cmath>
#include <cstdint>
#include <deque>
#include <optional>

namespace b21tfa::reputation {
// A standing's tier and the way to the next one (0..1, 1 at the last tier), as Fusion Framework's reputation module reports it.
struct Position {
    std::size_t tier{};
    float progress{};
};

struct Change {
    std::size_t faction{};
    float before{};
    float after{};
    Position from, to;
    std::uint32_t sequence{};
};

struct Presentation {
    Change change;
    std::size_t tierStart{};
    std::size_t tierEnd{};
    std::size_t displayTierStart{};
    std::size_t displayTierEnd{};
    float percentStart{};
    float percentEnd{};
    bool levelUp{};
};

// FO76's meter: a gain within a tier fills it, a tier gain plays the level-up, a tier loss drains a full bar of the
// new tier.
inline Presentation Present(Change change)
{
    Presentation result{change};
    result.tierStart = change.from.tier;
    result.tierEnd = change.to.tier;
    result.levelUp = result.tierEnd > result.tierStart;
    result.displayTierStart = result.tierStart;
    result.displayTierEnd = result.tierEnd;
    result.percentStart = change.from.progress;
    result.percentEnd = change.to.progress;
    if (result.tierEnd < result.tierStart) {
        result.displayTierStart = result.tierEnd;
        result.percentStart = 1.0F;
    }
    return result;
}

class NotificationQueue {
public:
    void Push(Change change)
    {
        if (!std::isfinite(change.before) || !std::isfinite(change.after) || change.before == change.after) return;
        pending_.push_back(change);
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
    }

    bool Empty() const { return pending_.empty() && !active_; }

private:
    std::deque<Change> pending_;
    std::optional<Change> active_;
    std::uint32_t sequence_{};
};
}
