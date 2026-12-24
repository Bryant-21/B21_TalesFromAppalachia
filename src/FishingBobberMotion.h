#pragma once

#include "FishingSession.h"
#include "FishingWater.h"

namespace b21tfa::fishing {

struct BobberMotionSettings {
    float throwDuration{0.8f};
    float fakeDip{7.5f};
    float realDip{35.0f};
    float swayRadius{100.0f};
    float retractSpeed{800.0f};
    float failRetractSpeed{2400.0f};
    float leanSpeed{2.0f};
};

struct BobberPose {
    WaterPoint position;
    WaterPoint rotation;
};

struct BobberMotion {
    BobberMotionSettings settings;
    BobberPose pose;
    BobberPose release;
    float throwElapsed{};
    float lean{};
    bool visible{};
    bool retracting{};

    void Release(BobberPose anchor)
    {
        release = pose = anchor;
        throwElapsed = 0;
        visible = true;
        retracting = false;
    }

    void Hide() { visible = retracting = false; }

    void Retract(WaterPoint surface, WaterPoint waterOffset)
    {
        pose = {{surface.x - waterOffset.x, surface.y - waterOffset.y, surface.z - waterOffset.z}, {}};
        visible = retracting = true;
    }

    WaterPoint FishPosition(WaterPoint surface, WaterPoint waterOffset, float yaw, const Minigame& game) const
    {
        const auto radius = (1.0f - game.progress) * settings.swayRadius;
        const auto angle = yaw + game.FishRadians();
        return {surface.x - waterOffset.x + std::cos(angle) * radius,
                surface.y - waterOffset.y - std::sin(angle) * radius,
                surface.z - waterOffset.z - settings.realDip};
    }

    bool Advance(float seconds, const Session& session, const Input& input, WaterPoint surface,
                 WaterPoint waterOffset, float yaw, WaterPoint rodAnchor)
    {
        const auto targetLean = session.state == State::minigame ?
            std::clamp(input.useStick ? input.stickX : input.rotation, -1.0f, 1.0f) : 0.0f;
        lean += std::clamp(targetLean - lean, -settings.leanSpeed * seconds, settings.leanSpeed * seconds);
        const WaterPoint floating{surface.x - waterOffset.x, surface.y - waterOffset.y, surface.z - waterOffset.z};
        // CastingIdle confirms completion even if FO4 did not forward CullBobber.
        if (!visible && session.state == State::bobbering) Release({floating, {}});
        if (!visible) return false;
        if (retracting) {
            const WaterPoint direction{rodAnchor.x - pose.position.x, rodAnchor.y - pose.position.y, rodAnchor.z - pose.position.z};
            const auto length = std::sqrt(direction.x * direction.x + direction.y * direction.y + direction.z * direction.z);
            const auto speed = session.state == State::failure ? settings.failRetractSpeed : settings.retractSpeed;
            const auto fraction = length > 0 ? std::min(speed * seconds / length, 1.0f) : 0.0f;
            pose.position = {pose.position.x + direction.x * fraction, pose.position.y + direction.y * fraction,
                             pose.position.z + direction.z * fraction};
            pose.rotation = {};
        }
        if (session.state == State::throwing) {
            const auto previous = throwElapsed;
            throwElapsed += seconds;
            const auto t = std::clamp(throwElapsed / settings.throwDuration, 0.0f, 1.0f);
            const auto vertical = t * t * t * t * 2.2f - t * 1.2f;
            pose.position = {release.position.x + (floating.x - release.position.x) * t,
                             release.position.y + (floating.y - release.position.y) * t,
                             release.position.z + (floating.z - release.position.z) * vertical};
            pose.rotation = {release.rotation.x * (1.0f - t), release.rotation.y * (1.0f - t), release.rotation.z * (1.0f - t)};
            return previous < settings.throwDuration && throwElapsed >= settings.throwDuration;
        }
        if (session.state == State::minigame) {
            pose.position = FishPosition(surface, waterOffset, yaw, session.game);
        } else if (session.state == State::bobbering && session.bobber.state != BobState::hooked) {
            const auto& bobber = session.bobber;
            auto dipped = floating;
            if (bobber.fakeBobs == 0) dipped = FishPosition(surface, waterOffset, yaw, session.game);
            else dipped.z -= settings.fakeDip;
            float fraction{};
            if (bobber.state == BobState::submerged) fraction = 1.0f;
            else if (bobber.state == BobState::diving || bobber.state == BobState::rising) {
                const auto duration = bobber.fakeBobs != 0 ? bobber.settings.fakeDiveRiseDuration :
                    (bobber.state == BobState::diving ? bobber.settings.diveDuration : bobber.settings.riseDuration);
                const auto t = std::clamp(1.0f - bobber.remaining / duration, 0.0f, 1.0f);
                const auto decay = std::pow(2.0f, -10.0f * t);
                fraction = bobber.state == BobState::diving ? 1.0f - decay : decay;
            }
            pose.position = {floating.x + (dipped.x - floating.x) * fraction,
                             floating.y + (dipped.y - floating.y) * fraction,
                             floating.z + (dipped.z - floating.z) * fraction};
        }
        return false;
    }
};

}
