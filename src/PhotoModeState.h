#pragma once

#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

namespace b21tfa::photomode {

constexpr float kCameraSpeedMin = 0.1F, kCameraSpeedMax = 5.0F;

inline float CameraTranslationStep(float seconds, float speed)
{
    return std::clamp(seconds, 0.0F, 0.1F) * std::clamp(speed, kCameraSpeedMin, kCameraSpeedMax) * 100.0F;
}

inline float CameraRotationSpeed(float speed)
{
    return 0.75F * std::clamp(speed, kCameraSpeedMin, 1.0F);
}

class Restoration {
    std::vector<std::function<void()>> actions;
public:
    void Add(std::function<void()> action) { actions.push_back(std::move(action)); }
    unsigned Restore() noexcept
    {
        auto pending = std::move(actions);
        actions.clear();
        unsigned failures{};
        for (auto it = pending.rbegin(); it != pending.rend(); ++it) {
            try { (*it)(); } catch (...) { ++failures; }
        }
        return failures;
    }
};

struct CameraMotion {
    float forward{}, sideways{}, vertical{}, yaw{}, pitch{};
    bool forwardHeld{}, backHeld{}, leftHeld{}, rightHeld{}, upHeld{}, downHeld{};
    void UpdateButtons()
    {
        forward = float(forwardHeld) - float(backHeld);
        sideways = float(rightHeld) - float(leftHeld);
        vertical = float(upHeld) - float(downHeld);
    }
    void Clear() { *this = {}; }
};

struct MenuRepeat {
    int direction{-1};
    float next{};
    bool Trigger(int button, bool pressed, float held)
    {
        if (!pressed) { if (direction == button) direction = -1; return false; }
        if (direction != button || held == 0) { direction = button; next = 0.3F; return true; }
        if (held < next) return false;
        next = held + 0.05F;
        return true;
    }
};

template<class Point>
void Translate(Point& position, float yaw, const CameraMotion& motion, float seconds, float speed)
{
    const auto distance = std::clamp(seconds, 0.0F, 0.1F) * std::clamp(speed, 0.1F, 50.0F) * 100.0F;
    position.x += (std::sin(yaw) * motion.forward + std::cos(yaw) * motion.sideways) * distance;
    position.y += (std::cos(yaw) * motion.forward - std::sin(yaw) * motion.sideways) * distance;
    position.z += motion.vertical * distance;
}

template<class Quaternion>
void ApplyRoll(Quaternion& q, float radians)
{
    const auto c = std::cos(radians * 0.5F), s = std::sin(radians * 0.5F);
    q = {q.w * c - q.y * s, q.x * c - q.z * s, q.y * c + q.w * s, q.z * c + q.x * s};
}

}
