#pragma once

#include "FishingSimulation.h"

namespace b21tfa::fishing {

struct Controls {
    Input input;
    float mouseRadius{500.0f};

    void Keyboard(bool left, bool right)
    {
        input.rotation = static_cast<float>(right) - static_cast<float>(left);
        input.stickX = input.stickY = 0;
        input.useStick = false;
        input.useMouse = false;
    }

    void Mouse(float x, float y)
    {
        input.useMouse = true;
        input.stickX += x / mouseRadius;
        input.stickY += y / mouseRadius;
        Clamp();
    }

    void Stick(float x, float y)
    {
        input.useMouse = false;
        input.stickX = x;
        input.stickY = -y;
        Clamp();
    }

    float DotRadians() const
    {
        return WrapDegrees(90.0f - std::atan2(input.stickX, input.stickY) * 57.2957763671875f) *
            0.01745329238474369f;
    }

    float DotProgress() const
    {
        return 1.0f - std::sqrt(input.stickX * input.stickX + input.stickY * input.stickY);
    }

private:
    void Clamp()
    {
        input.useStick = true;
        const auto length = std::sqrt(input.stickX * input.stickX + input.stickY * input.stickY);
        if (length > 1.0f) {
            input.stickX /= length;
            input.stickY /= length;
        }
    }
};

}
