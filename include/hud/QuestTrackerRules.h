#pragma once

#include <algorithm>
#include <cstdint>
#include <format>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace fusionhud::questtracker {

enum class State : std::uint8_t { kInProgress = 1, kComplete = 2, kFailed = 3 };
enum class DisplayType : std::uint8_t { kNone, kMain, kSide, kMisc, kEvent, kOther };

struct Objective
{
    std::uint32_t id{};
    std::string title;
    State state{State::kInProgress};
    bool orObjective{};
    float timer{-1};
    float progress{-1};
    bool twoWay{}, optional{};
    std::string left, right, alert;
};

struct Quest
{
    std::uint32_t id{};
    std::string title;
    DisplayType type{DisplayType::kNone};
    State state{State::kInProgress};
    float timer{-1};
    std::vector<Objective> objectives;
};

// A finished row stays long enough for the Complete timeline (under two seconds) before it fades out. FO4 keeps
// finished objectives in its list, so the tracker times that hand-off itself.
inline constexpr double kLingerSeconds = 3.0;
inline constexpr std::size_t kMaxQuests = 4;
inline constexpr std::size_t kMaxObjectives = 3;

// HUDQuestTrackerEntry.TIMER_CRITICAL_THRESHOLD: the timer turns to the warning red in its last minute.
inline constexpr bool TimerCritical(float seconds) { return seconds >= 0 && seconds < 60; }

// GlobalFunc.FormatTimeString: [dd:][hh:]mm:ss, each part two digits, "0:ss" under a minute.
inline std::string TimerText(float seconds)
{
    const auto total = static_cast<long long>(std::max(seconds, 0.0F));
    const long long days = total / 86400, hours = total % 86400 / 3600, minutes = total % 3600 / 60, rest = total % 60;
    if (days > 0) return std::format("{:02}:{:02}:{:02}:{:02}", days, hours, minutes, rest);
    if (hours > 0) return std::format("{:02}:{:02}:{:02}", hours, minutes, rest);
    if (minutes > 0) return std::format("{:02}:{:02}", minutes, rest);
    return std::format("0:{:02}", rest);
}

// A two-way meter fills from its centre; 0 is all left, 1 all right.
inline std::pair<float, float> MeterSpan(float progress, bool twoWay)
{
    const float value = std::clamp(progress, 0.0F, 1.0F);
    if (!twoWay) return {0.0F, value};
    return {std::min(value, 0.5F), std::max(value, 0.5F)};
}

// A tracked objective's target reference and the handle its compass marker sits on: the first door on its path for a
// target in another cell (TESQuestTarget::REF_DATA::GetTrackingRef), else the reference. 0 is none.
struct TargetHandles {
    std::uint32_t reference{}, compass{};
};

// One objective's targets, objectives in FO4's order: a compass row takes the first objective's text and counts the
// objectives sharing it; a floating label shared by two objectives shows none.
template <class CompassRow>
void MarkTargets(const std::string& text, const std::vector<TargetHandles>& targets, std::map<std::uint32_t, std::string>& floating,
                 std::map<std::uint32_t, CompassRow>& compass)
{
    std::vector<std::uint32_t> marked, labelled;
    for (const auto& [reference, at] : targets) {
        if (at && std::find(marked.begin(), marked.end(), at) == marked.end()) {
            marked.push_back(at);
            auto& row = compass[at];
            if (row.text.empty()) row.text = text;
            ++row.count;
        }
        if (!reference || std::find(labelled.begin(), labelled.end(), reference) != labelled.end()) continue;
        labelled.push_back(reference);
        if (auto [label, unique] = floating.emplace(reference, text); !unique) label->second.clear();
    }
}

class Tracker
{
public:
    // `live` is every tracked quest FO4 lists now, its objectives in FO4's order and in any state. `ended` gives the
    // outcome of listed quests that have left `live`; one absent from both was untracked and leaves at once.
    std::vector<Quest> Update(double now, std::vector<Quest> live, const std::map<std::uint32_t, State>& ended)
    {
        std::vector<Quest> next;
        std::map<std::uint32_t, State> outcomes = ended;
        for (auto& quest : live) {
            if (quest.state != State::kInProgress) {
                outcomes[quest.id] = quest.state;
                continue;
            }
            outcomes.erase(quest.id);
            questUntil_.erase(quest.id);
            const auto* before = Shown(quest.id);
            std::vector<Objective> kept;
            for (const auto& objective : quest.objectives) {
                if (objective.state == State::kInProgress) {
                    kept.push_back(objective);
                    continue;
                }
                const std::pair key{quest.id, objective.id};
                auto until = objectiveUntil_.find(key);
                if (until == objectiveUntil_.end()) {
                    if (!before || std::none_of(before->objectives.begin(), before->objectives.end(), [&](const Objective& row) {
                            return row.id == objective.id && row.state == State::kInProgress;
                        }))
                        continue;
                    until = objectiveUntil_.emplace(key, now + kLingerSeconds).first;
                }
                if (now < until->second) kept.push_back(objective);
            }
            quest.objectives = std::move(kept);
            if (!quest.objectives.empty()) next.push_back(std::move(quest));
        }
        for (const auto& quest : shown_) {
            if (std::any_of(next.begin(), next.end(), [&](const Quest& row) { return row.id == quest.id; })) continue;
            auto until = questUntil_.find(quest.id);
            if (until == questUntil_.end()) {
                const auto outcome = outcomes.find(quest.id);
                if (outcome == outcomes.end() || outcome->second == State::kInProgress) continue;
                until = questUntil_.emplace(quest.id, std::pair{now + kLingerSeconds, outcome->second}).first;
            }
            if (now >= until->second.first) continue;
            auto finished = quest;
            finished.state = until->second.second;
            finished.timer = -1;
            for (auto& objective : finished.objectives)
                if (objective.state == State::kInProgress) objective.state = finished.state;
            next.push_back(std::move(finished));
        }
        for (const auto& quest : next) order_.emplace(quest.id, sequence_++);
        std::stable_sort(next.begin(), next.end(), [&](const Quest& left, const Quest& right) {
            const bool leftEvent = left.type == DisplayType::kEvent, rightEvent = right.type == DisplayType::kEvent;
            return leftEvent != rightEvent ? leftEvent : order_.at(left.id) < order_.at(right.id);
        });
        if (next.size() > kMaxQuests) next.resize(kMaxQuests);
        for (auto& quest : next)
            if (quest.objectives.size() > kMaxObjectives) quest.objectives.resize(kMaxObjectives);
        std::erase_if(objectiveUntil_, [&](const auto& row) { return row.second <= now; });
        std::erase_if(questUntil_, [&](const auto& row) { return row.second.first <= now; });
        std::erase_if(order_, [&](const auto& row) {
            return std::none_of(next.begin(), next.end(), [&](const Quest& quest) { return quest.id == row.first; });
        });
        shown_ = next;
        return next;
    }

    std::vector<std::uint32_t> ShownQuests() const
    {
        std::vector<std::uint32_t> ids;
        for (const auto& quest : shown_) ids.push_back(quest.id);
        return ids;
    }

    void Clear()
    {
        shown_.clear();
        objectiveUntil_.clear();
        questUntil_.clear();
        order_.clear();
    }

private:
    const Quest* Shown(std::uint32_t id) const
    {
        const auto found = std::find_if(shown_.begin(), shown_.end(), [&](const Quest& quest) { return quest.id == id; });
        return found == shown_.end() ? nullptr : &*found;
    }

    std::vector<Quest> shown_;
    std::map<std::pair<std::uint32_t, std::uint32_t>, double> objectiveUntil_;
    std::map<std::uint32_t, std::pair<double, State>> questUntil_;
    std::map<std::uint32_t, std::uint64_t> order_;
    std::uint64_t sequence_{};
};

}
