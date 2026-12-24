#pragma once

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>

namespace b21tfa::fishing {

struct Fish {
    float startProgress{};
    float drawInSpeed{};
    float escapeSpeed{};
    int minStamina{};
    int maxStamina{};
    float minJumpDelay{};
    float maxJumpDelay{};
    float jumpSpeed{};
    float minJumpDistance{};
    float maxJumpDistance{};
    float minInitialAngleDistance{};
    float maxInitialAngleDistance{};
};

struct Settings {
    float reelSizeDegrees{50.0f};
    float rotationSpeed{140.0f};
    float jumpInReelMultiplier{0.8f};
    float exhaustedJumpMultiplier{0.7f};
    float exhaustedDelayMultiplier{2.0f};
    float exhaustedReelMultiplier{1.5f};
    float startDelay{1.0f};
    float minBobDelay{2.0f};
    float maxBobDelay{6.0f};
    int minFakeBobs{2};
    int maxFakeBobs{6};
    float diveDuration{0.75f};
    float submergedDuration{1.0f};
    float riseDuration{1.0f};
    float fakeDiveRiseDuration{0.15f};
    float fakeSubmergedDuration{};
    float joystickDeadzone{0.2f};
};

struct Modifiers {
    float reelSize{1.0f};
    float rotationSpeed{1.0f};
    float drawInSpeed{1.0f};
    float escapeSpeed{1.0f};
    float bobTime{1.0f};
    float fewerFakeBobs{};
};

class Random {
public:
    explicit Random(std::uint64_t seed) : counter_(seed) {}

    float Between(float minimum, float maximum)
    {
        auto [value, base] = Squares();
        const float unit = static_cast<float>((value * value + base + kKey) >> 40) *
                           0x1p-24f * 0.9999899864196777f;
        return unit * (maximum - minimum) + minimum;
    }

    int Integer(int minimum, int maximum)
    {
        return static_cast<int>(Between(0.0f, 1.0f) * static_cast<float>(maximum - minimum)) + minimum;
    }

    float Sign()
    {
        auto [value, base] = Squares();
        const auto fourth = value * value + base + kKey;
        value = std::rotr(fourth, 32);
        const auto result = static_cast<std::uint32_t>((value * value + base) >> 32) ^
                            static_cast<std::uint32_t>(fourth);
        return result > 0x7FFFFFFEu ? -1.0f : 1.0f;
    }

private:
    struct Round { std::uint64_t value; std::uint64_t base; };
    Round Squares()
    {
        const auto base = counter_++ * kKey;
        auto value = std::rotr((base + 1) * base, 32);
        value = std::rotr(value * value + base + kKey, 32);
        return {std::rotr(value * value + base, 32), base};
    }
    static constexpr std::uint64_t kKey = 0xFB97386EDE426FA1ULL;
    std::uint64_t counter_;
};

inline float WrapDegrees(float angle)
{
    if (angle > 360.0f) return std::fmod(angle, 360.0f);
    if (angle < 0.0f) return std::fmod(angle, 360.0f) + 360.0f;
    return angle;
}

inline float AngleDifference(float target, float current)
{
    auto difference = target - current;
    if (difference > 180.0f) difference -= 360.0f;
    else if (difference < -180.0f) difference += 360.0f;
    return difference;
}

struct Input {
    float rotation{};
    float stickX{};
    float stickY{};
    bool useStick{};
    bool useMouse{};
};

enum class CatchResult { playing, caught, escaped };

struct Minigame {
    Fish fish;
    Settings settings;
    Modifiers modifiers;
    float reelAngle{};
    float fishAngle{};
    float targetAngle{};
    float progress{};
    float jumpRemaining{};
    float elapsed{};
    int stamina{};
    CatchResult result{CatchResult::playing};

    void Cast(Random& random)
    {
        reelAngle = random.Between(0.0f, 360.0f);
        const auto distance = random.Between(fish.minInitialAngleDistance, fish.maxInitialAngleDistance);
        fishAngle = WrapDegrees(reelAngle + distance * random.Sign());
        targetAngle = fishAngle;
        progress = fish.startProgress;
        result = CatchResult::playing;
    }

    void Hook(Random& random)
    {
        jumpRemaining = random.Between(fish.minJumpDelay, fish.maxJumpDelay);
        stamina = random.Integer(fish.minStamina, fish.maxStamina);
        elapsed = 0.0f;
        result = CatchResult::playing;
    }

    bool FishInReel() const
    {
        return std::abs(AngleDifference(fishAngle, reelAngle)) <= ReelSizeDegrees() * 0.5f;
    }

    float ReelSizeDegrees() const { return settings.reelSizeDegrees * modifiers.reelSize; }
    float SlicePercent() const { return ReelSizeDegrees() * 0.2777777910232544f; }
    float SliceStartDegrees() const { return reelAngle - ReelSizeDegrees() * 0.5f; }
    float FishRadians() const { return fishAngle * 0.01745329238474369f; }

    CatchResult Advance(float seconds, const Input& input, Random& random)
    {
        if (result != CatchResult::playing) return result;
        const auto fishStep = seconds * fish.jumpSpeed;
        fishAngle = WrapDegrees(fishAngle + std::clamp(AngleDifference(targetAngle, fishAngle), -fishStep, fishStep));
        const bool inReel = FishInReel();
        float speed = fish.drawInSpeed * modifiers.drawInSpeed;
        if (stamina < 1) speed *= settings.exhaustedReelMultiplier;
        elapsed += seconds;
        if (elapsed >= settings.startDelay) {
            if (!inReel) speed = -fish.escapeSpeed * modifiers.escapeSpeed;
            progress = std::clamp(progress + speed * seconds, 0.0f, 1.0f);
        }
        if (progress == 1.0f) result = CatchResult::caught;
        else if (progress == 0.0f) result = CatchResult::escaped;

        // Containment is tested before applying this frame's player rotation.
        const float rotationStep = seconds * settings.rotationSpeed * modifiers.rotationSpeed;
        const auto deadzone = input.useMouse ? 0.0f : settings.joystickDeadzone;
        const bool activeStick = input.useStick &&
            input.stickX * input.stickX + input.stickY * input.stickY >
            deadzone * deadzone;
        if (activeStick) {
            const auto target = WrapDegrees(90.0f - std::atan2(input.stickX, input.stickY) * 57.2957763671875f);
            const auto difference = std::fmod((target - reelAngle) + 540.0f, 360.0f) - 180.0f;
            reelAngle = input.useMouse ? target :
                WrapDegrees(reelAngle + std::clamp(difference, -rotationStep, rotationStep));
        } else if (input.rotation != 0.0f) {
            reelAngle = WrapDegrees(reelAngle + input.rotation * rotationStep);
        }

        // A timer that crosses zero schedules its jump on the next update.
        if (jumpRemaining > 0.0f) {
            jumpRemaining -= seconds;
        } else {
            jumpRemaining = random.Between(fish.minJumpDelay, fish.maxJumpDelay);
            if (stamina > 0) --stamina;
            const auto sign = random.Sign();
            auto jump = random.Between(fish.minJumpDistance, fish.maxJumpDistance) * sign;
            if (inReel) jump *= settings.jumpInReelMultiplier;
            if (stamina < 1) {
                jump *= settings.exhaustedJumpMultiplier;
                jumpRemaining *= settings.exhaustedDelayMultiplier;
            }
            targetAngle = WrapDegrees(targetAngle + jump);
        }
        return result;
    }
};

enum class BobState { idle, waiting, diving, submerged, rising, hooked };
enum class BobEvent { none, fakeBite, realBite, missed };

struct Bobber {
    Settings settings;
    Modifiers modifiers;
    BobState state{BobState::idle};
    int fakeBobs{};
    float remaining{};

    void Cast(Random& random)
    {
        const auto maximum = settings.maxFakeBobs - static_cast<int>(modifiers.fewerFakeBobs);
        fakeBobs = maximum == 0 ? 0 : random.Integer(settings.minFakeBobs, maximum);
        const auto firstDelay = std::clamp(settings.maxBobDelay * modifiers.bobTime,
                                          settings.minBobDelay, settings.maxBobDelay);
        remaining = random.Between(settings.minBobDelay, firstDelay);
        state = BobState::waiting;
    }

    bool CanHook() const
    {
        return fakeBobs == 0 && (state == BobState::diving || state == BobState::submerged);
    }

    bool Hook()
    {
        const auto caught = CanHook();
        state = caught ? BobState::hooked : BobState::idle;
        return caught;
    }

    BobEvent Advance(float seconds, Random& random)
    {
        if (state == BobState::idle || state == BobState::hooked) return BobEvent::none;
        remaining -= seconds;
        if (remaining > 0.0f) return BobEvent::none;
        switch (state) {
        case BobState::waiting:
            remaining = fakeBobs == 0 ? settings.diveDuration : settings.fakeDiveRiseDuration;
            state = BobState::diving;
            return fakeBobs == 0 ? BobEvent::realBite : BobEvent::fakeBite;
        case BobState::diving:
            remaining = fakeBobs == 0 ? settings.submergedDuration : settings.fakeSubmergedDuration;
            state = BobState::submerged;
            break;
        case BobState::submerged:
            remaining = fakeBobs == 0 ? settings.riseDuration : settings.fakeDiveRiseDuration;
            state = BobState::rising;
            break;
        case BobState::rising:
            if (fakeBobs == 0) {
                state = BobState::idle;
                return BobEvent::missed;
            }
            --fakeBobs;
            remaining = random.Between(settings.minBobDelay, settings.maxBobDelay);
            state = BobState::waiting;
            break;
        default: break;
        }
        return BobEvent::none;
    }
};

}
