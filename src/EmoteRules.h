#pragma once

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <string_view>

namespace b21tfa::emotes {

inline constexpr float kThirdPersonTimeout = 1.5f;
inline constexpr float kConfirmWindow = 3.0f;
inline constexpr float kMaxDuration = 120.0f;
inline constexpr int kMaxDiceFaces = 100;

enum class Kind { human, icon, pet };

struct CatalogRow {
    std::string sourceID, categoryID, idleID, name, kind, icon;
    std::string animation, animationFemale, animationPowerArmor;
    double duration{};
    int diceFaces{};
};

struct Row {
    std::uint32_t sourceID{};
    std::uint32_t categoryID{};
    std::uint32_t idleID{};
    Kind kind{Kind::human};
    std::string name, icon, animation, animationFemale, animationPowerArmor;
    float duration{};
    int diceFaces{};
};

[[nodiscard]] inline std::optional<std::uint32_t> ParseLocalID(std::string_view text) {
    std::uint32_t id{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), id, 16);
    if (text.empty() || error != std::errc{} || end != text.data() + text.size() || !id || id > 0xFFFFFF)
        return std::nullopt;
    return id;
}

[[nodiscard]] inline bool IsClipPath(std::string_view path) {
    if (path.size() < 5 || path.find("..") != std::string_view::npos || path.find(':') != std::string_view::npos)
        return false;
    std::string extension{path.substr(path.size() - 4)};
    std::ranges::transform(extension, extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return extension == ".hkx";
}

// Returns the validated row, or nullopt with a reason for the log.
[[nodiscard]] inline std::optional<Row> ValidateRow(const CatalogRow& raw, const std::set<std::uint32_t>& categories,
    std::string& reason) {
    Row row;
    const auto source = ParseLocalID(raw.sourceID);
    if (!source) { reason = "invalid source_id"; return std::nullopt; }
    row.sourceID = *source;
    const auto category = ParseLocalID(raw.categoryID);
    if (!category || !categories.contains(*category)) { reason = "unknown category_id"; return std::nullopt; }
    row.categoryID = *category;
    if (raw.kind == "human") row.kind = Kind::human;
    else if (raw.kind == "icon") row.kind = Kind::icon;
    else if (raw.kind == "pet") row.kind = Kind::pet;
    else { reason = "unknown kind"; return std::nullopt; }
    if (raw.name.empty() || raw.icon.empty()) { reason = "missing name or icon"; return std::nullopt; }
    if (!(raw.duration > 0 && raw.duration <= kMaxDuration)) { reason = "duration out of range"; return std::nullopt; }
    if (raw.diceFaces < 0 || raw.diceFaces > kMaxDiceFaces) { reason = "dice_faces out of range"; return std::nullopt; }
    row.name = raw.name;
    row.icon = raw.icon;
    row.duration = static_cast<float>(raw.duration);
    row.diceFaces = raw.diceFaces;
    if (row.kind == Kind::icon) return row;
    const auto idle = ParseLocalID(raw.idleID);
    if (!idle) { reason = "invalid idle_id"; return std::nullopt; }
    row.idleID = *idle;
    for (const auto* clip : {&raw.animation, &raw.animationFemale, &raw.animationPowerArmor})
        if (!clip->empty() && !IsClipPath(*clip)) { reason = "invalid animation path"; return std::nullopt; }
    if (raw.animation.empty() && raw.animationFemale.empty() && raw.animationPowerArmor.empty()) {
        reason = "no animation";
        return std::nullopt;
    }
    row.animation = raw.animation;
    row.animationFemale = raw.animationFemale;
    row.animationPowerArmor = raw.animationPowerArmor;
    return row;
}

// Empty result: the row cannot play for this body. PA needs both a verified PA route and a PA clip.
[[nodiscard]] inline std::string_view ChooseClip(const Row& row, bool female, bool powerArmor, bool powerArmorRoute) {
    if (row.kind != Kind::human) return {};
    if (powerArmor) return powerArmorRoute ? std::string_view{row.animationPowerArmor} : std::string_view{};
    const std::string_view preferred{female ? row.animationFemale : row.animation};
    return preferred.empty() ? std::string_view{female ? row.animation : row.animationFemale} : preferred;
}

[[nodiscard]] inline bool Offered(const Row& row, bool female, bool powerArmor, bool powerArmorRoute) {
    return row.kind == Kind::icon || !ChooseClip(row, female, powerArmor, powerArmorRoute).empty();
}

[[nodiscard]] inline std::string DiceText(int faces, std::uint32_t random) {
    return faces > 0 ? std::to_string(1 + random % static_cast<std::uint32_t>(faces)) : std::string{};
}

// FO4 swaps the player's behavior graph one queued task after ForceThirdPerson; an idle
// requested before that lands in the first-person graph and never plays.
class ThirdPersonWait {
public:
    enum class Step { wait, play, fail };
    void Begin(bool forcedThirdPerson) {
        waiting_ = forcedThirdPerson;
        elapsed_ = 0;
        visibleTicks_ = 0;
    }
    [[nodiscard]] Step Advance(float delta, bool thirdPersonVisible) {
        if (!waiting_) return Step::play;
        elapsed_ += std::max(0.0f, delta);
        visibleTicks_ = thirdPersonVisible ? visibleTicks_ + 1 : 0;
        if (visibleTicks_ >= 2) {
            waiting_ = false;
            return Step::play;
        }
        return elapsed_ > kThirdPersonTimeout ? Step::fail : Step::wait;
    }
private:
    bool waiting_{};
    float elapsed_{};
    unsigned visibleTicks_{};
};

struct OpeningButton {
    int device{-1};
    int code{-1};
    bool Consume(int inputDevice, int inputCode, bool released) {
        if (device != inputDevice || code != inputCode) return false;
        if (released) { device = -1; code = -1; }
        return true;
    }
};

// Emote key: a tap replays the last emote, a 0.4 s hold opens the wheel. Arming only on a
// fresh press keeps a hold carried out of a menu (stale heldDownSecs) from doing either.
struct TapHold {
    static constexpr float kSeconds = 0.4f;
    enum class Result { none, tap, hold };
    bool armed{};
    Result Update(bool justPressed, bool released, float heldSeconds) {
        if (justPressed) armed = true;
        if (!armed || (!released && heldSeconds < kSeconds)) return Result::none;
        armed = false;
        return heldSeconds < kSeconds ? Result::tap : Result::hold;
    }
};

// FO4 hands a left click to the wheel as a raw mouse button, never as a Scaleform click. Hover has
// already selected the slot under the cursor, so the click acts on that slot's ring.
enum class WheelRing { unknown, none, inner, outer };
[[nodiscard]] inline const char* ClickAction(WheelRing ring) {
    switch (ring) {
    case WheelRing::inner: return "Expand";
    case WheelRing::none: return nullptr;
    default: return "Accept";
    }
}

struct Context {
    bool gameActive{};
    bool menuBlocked{};
    bool textEntry{};
    bool alive{};
    bool hasBody{};
    bool onFoot{};
    bool standing{};
    bool dry{};
    bool peaceful{};
    bool playerControlled{};
    bool ordinaryCamera{};

    [[nodiscard]] bool Allowed() const {
        return gameActive && !menuBlocked && !textEntry && alive && hasBody && onFoot &&
            standing && dry && peaceful && playerControlled && ordinaryCamera;
    }
};

class Lifecycle {
public:
    enum class Phase { idle, opening, wheel, closing, playing };

    [[nodiscard]] bool Open(const Context& context) {
        if (phase_ != Phase::idle || !context.Allowed()) return false;
        phase_ = Phase::opening;
        ++generation_;
        return true;
    }
    // A tap replay skips the wheel and goes straight to the phase Play expects.
    [[nodiscard]] bool Replay(const Context& context) {
        if (phase_ != Phase::idle || !context.Allowed()) return false;
        phase_ = Phase::closing;
        ++generation_;
        return true;
    }
    [[nodiscard]] bool Shown(std::uint64_t token) {
        if (token != generation_ || phase_ != Phase::opening) return false;
        phase_ = Phase::wheel;
        return true;
    }
    [[nodiscard]] bool Select(std::uint64_t token) {
        if (token != generation_ || phase_ != Phase::wheel) return false;
        phase_ = Phase::closing;
        return true;
    }
    [[nodiscard]] bool Play(std::uint64_t token, const Context& context) {
        if (token != generation_ || phase_ != Phase::closing || !context.Allowed()) return false;
        phase_ = Phase::playing;
        confirmed_ = false;
        return true;
    }
    [[nodiscard]] bool Confirm(std::uint64_t token) {
        if (token != generation_ || phase_ != Phase::playing || confirmed_) return false;
        confirmed_ = true;
        return true;
    }
    [[nodiscard]] bool CancelBlockedWheel(const Context& context) {
        if ((phase_ != Phase::opening && phase_ != Phase::wheel) || context.Allowed()) return false;
        Reset();
        return true;
    }
    void Reset() {
        ++generation_;
        phase_ = Phase::idle;
        confirmed_ = false;
    }
    [[nodiscard]] Phase State() const { return phase_; }
    [[nodiscard]] std::uint64_t Generation() const { return generation_; }
    [[nodiscard]] bool Confirmed() const { return confirmed_; }
private:
    Phase phase_{Phase::idle};
    std::uint64_t generation_{};
    bool confirmed_{};
};

}
