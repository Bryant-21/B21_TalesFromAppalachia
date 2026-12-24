#pragma once

#include "FishingSession.h"
#include "FishingWater.h"

namespace b21tfa::fishing {

struct LineSettings {
    float maxLength{600.0f};
    float thickness{0.2f};
    float defaultSlack{0.25f};
    float castTightDuration{0.8f};
};

struct LineShape {
    WaterPoint center;
    WaterPoint halfExtents;
    float thickness{};
    float slack{};
};

struct LineMotion {
    LineSettings settings;
    float slack{};

    std::optional<LineShape> Advance(WaterPoint start, WaterPoint end, const Session& session,
                                     float castElapsed, float seconds)
    {
        const WaterPoint difference{end.x - start.x, end.y - start.y, end.z - start.z};
        const auto squaredLength = difference.x * difference.x + difference.y * difference.y + difference.z * difference.z;
        if (!(squaredLength < settings.maxLength * settings.maxLength)) return std::nullopt;
        auto target = settings.defaultSlack;
        if (session.state == State::bobbering) {
            if (session.bobber.state != BobState::waiting && session.bobber.state != BobState::rising)
                target = session.bobber.fakeBobs == 0 ? 0.0f : target * 0.7692307829856873f;
        } else if (session.state == State::minigame || session.state == State::success || session.state == State::failure ||
                   (session.state == State::throwing && castElapsed < settings.castTightDuration)) {
            target = 0.0f;
        }
        slack += std::clamp(target - slack, -2.0f * seconds, 2.0f * seconds);
        return LineShape{{(start.x + end.x) * 0.5f, (start.y + end.y) * 0.5f, (start.z + end.z) * 0.5f},
                         {difference.x * 0.5f, difference.y * 0.5f, difference.z * 0.5f}, settings.thickness, slack};
    }
};

}
