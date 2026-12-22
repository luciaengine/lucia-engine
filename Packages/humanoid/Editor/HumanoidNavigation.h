#pragma once

#include "SceneView/SceneViewport/SceneViewCameraGesture.h"

#include <glm/vec2.hpp>

#include <algorithm>
#include <cmath>
#include <string>

namespace GameEngine::Humanoid::Navigation
{
constexpr float kMinZoom = 0.25f;
constexpr float kMaxZoom = 12.f;
constexpr float kDollySpeed = 0.01f;
constexpr float kFlyZoomRate = 1.6f;
constexpr float kFlyPanSpeedPx = 420.f;

struct Settings
{
    float LookSensitivity = 0.15f;
    bool InvertY = false;
    float FastMoveMultiplier = 3.f;
    bool ScrollWheelDollyEnabled = true;
    bool ScrollWheelDollyReversed = false;
};

struct CameraState
{
    float Yaw = 0.f;
    float Pitch = 0.f;
    glm::vec2 Pan{};
    float Zoom = 1.f;
    std::string Frame;
};

struct FlyInput
{
    bool Forward = false;
    bool Backward = false;
    bool Left = false;
    bool Right = false;
    bool Up = false;
    bool Down = false;
    bool Faster = false;
};

inline void ApplyOrbitDelta(CameraState& state, glm::vec2 deltaPx, const Settings& settings)
{
    const float sens = settings.LookSensitivity;
    const float pitchSign = settings.InvertY ? -1.f : 1.f;
    state.Yaw = std::remainder(state.Yaw + deltaPx.x * sens, 360.f);
    state.Pitch = std::clamp(state.Pitch + deltaPx.y * sens * pitchSign, -89.9f, 89.9f);
}

inline void ApplyPanDelta(CameraState& state, glm::vec2 deltaPx, bool shiftLock, bool perspective)
{
    if (shiftLock && !perspective)
    {
        if (std::fabs(deltaPx.x) >= std::fabs(deltaPx.y))
            deltaPx.y = 0.f;
        else
            deltaPx.x = 0.f;
    }
    state.Pan += deltaPx;
}

inline void ApplyDollyDelta(CameraState& state, float deltaX)
{
    const float factor = std::exp(deltaX * kDollySpeed);
    state.Zoom = std::clamp(state.Zoom * factor, kMinZoom, kMaxZoom);
}

inline bool ApplyScrollZoom(CameraState& state, float scrollY, const Settings& settings)
{
    if (!settings.ScrollWheelDollyEnabled || scrollY == 0.f)
        return false;
    const float dir = settings.ScrollWheelDollyReversed ? -scrollY : scrollY;
    const float factor = dir > 0.f ? 1.1f : (1.f / 1.1f);
    state.Zoom = std::clamp(state.Zoom * factor, kMinZoom, kMaxZoom);
    return true;
}

inline bool ApplyFlyStep(CameraState& state, const FlyInput& input, float deltaSeconds, const Settings& settings)
{
    if (deltaSeconds <= 0.f)
        return false;
    const float speed = input.Faster ? settings.FastMoveMultiplier : 1.f;
    const float forward = (input.Forward ? 1.f : 0.f) - (input.Backward ? 1.f : 0.f);
    const float right = (input.Right ? 1.f : 0.f) - (input.Left ? 1.f : 0.f);
    const float up = (input.Up ? 1.f : 0.f) - (input.Down ? 1.f : 0.f);
    if (forward == 0.f && right == 0.f && up == 0.f)
        return false;
    if (forward != 0.f)
        state.Zoom = std::clamp(state.Zoom * std::exp(forward * kFlyZoomRate * speed * deltaSeconds), kMinZoom, kMaxZoom);
    if (right != 0.f)
        state.Pan.x -= right * kFlyPanSpeedPx * speed * deltaSeconds;
    if (up != 0.f)
        state.Pan.y += up * kFlyPanSpeedPx * speed * deltaSeconds;
    return true;
}

inline void ApplyFrame(CameraState& state, bool frameAll)
{
    state.Pan = {};
    state.Zoom = 1.f;
    state.Frame = frameAll ? "Body" : "";
}
} // namespace GameEngine::Humanoid::Navigation
