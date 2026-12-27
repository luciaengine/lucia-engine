#include "SceneView/SceneViewport/SceneViewGamepadNavigation.h"

#include "Input/GamepadCodes.h"
#include "Input/InputSystem.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine
{
namespace
{
constexpr float kMoveStickDeadzone = 0.15f;
constexpr float kMoveStickExponent = 1.25f;
constexpr float kLookStickDeadzone = 0.15f;
constexpr float kLookStickExponent = 1.6f;
constexpr float kTriggerDeadzone = 0.08f;
constexpr float kTriggerPressThreshold = 0.25f;
constexpr float kDefaultLookSensitivity = 0.2f;
constexpr float kMinLookScale = 0.25f;
constexpr float kMaxLookScale = 3.0f;
constexpr float kBaseYawSpeedDegPerSec = 180.0f;
constexpr float kBasePitchSpeedDegPerSec = 135.0f;
constexpr float kBaseMoveSpeedMultiplier = 2.0f;
constexpr float kSlowMoveMultiplier = 0.25f;

float SanitizeAxis(float value)
{
    return std::isfinite(value) ? value : 0.0f;
}

Mathematics::Vector2 ApplyRadialDeadzone(float x, float y, float deadzone, float exponent)
{
    x = SanitizeAxis(x);
    y = SanitizeAxis(y);
    const float magnitude = std::sqrt(x * x + y * y);
    if (magnitude <= deadzone || magnitude <= 0.0f)
        return {};
    const float clamped = std::min(magnitude, 1.0f);
    const float normalized = (clamped - deadzone) / (1.0f - deadzone);
    const float scaled = std::pow(Math::Clamp01(normalized), exponent);
    const float invMag = 1.0f / magnitude;
    return Mathematics::Vector2(x * invMag * scaled, y * invMag * scaled);
}

float ApplyTriggerDeadzone(float value, float deadzone)
{
    value = Math::Clamp01(SanitizeAxis(value));
    if (value <= deadzone)
        return 0.0f;
    return (value - deadzone) / (1.0f - deadzone);
}

float ResolveSpeedMultiplier(const Input::InputSystem& input, int pad, float fastMoveMultiplier)
{
    const bool fastHeld = input.IsGamepadButtonDown(pad, Input::GamepadButton::RightBumper) ||
                          input.IsGamepadButtonDown(pad, Input::GamepadButton::LeftThumb);
    const bool slowHeld = input.IsGamepadButtonDown(pad, Input::GamepadButton::LeftBumper);
    if (fastHeld && !slowHeld)
        return fastMoveMultiplier * kBaseMoveSpeedMultiplier;
    if (slowHeld && !fastHeld)
        return kSlowMoveMultiplier * kBaseMoveSpeedMultiplier;
    return kBaseMoveSpeedMultiplier;
}
} // namespace

SceneViewGamepadInput SampleSceneViewGamepadNavigation(const Input::InputSystem& input,
                                                       float deltaSeconds,
                                                       bool fixedViewControls,
                                                       float lookSensitivity,
                                                       bool invertY,
                                                       float fastMoveMultiplier)
{
    if (deltaSeconds <= 0.0f || !std::isfinite(deltaSeconds))
        return {};

    for (int pad = 0; pad < Input::kMaxGamepads; ++pad)
    {
        if (!input.IsGamepadConnected(pad))
            continue;

        const Mathematics::Vector2 leftStick = ApplyRadialDeadzone(
            input.GetGamepadAxis(pad, Input::GamepadAxis::LeftX),
            input.GetGamepadAxis(pad, Input::GamepadAxis::LeftY),
            kMoveStickDeadzone,
            kMoveStickExponent);
        const Mathematics::Vector2 rightStick = ApplyRadialDeadzone(
            input.GetGamepadAxis(pad, Input::GamepadAxis::RightX),
            input.GetGamepadAxis(pad, Input::GamepadAxis::RightY),
            kLookStickDeadzone,
            kLookStickExponent);
        const float leftTrigger = ApplyTriggerDeadzone(
            input.GetGamepadAxis(pad, Input::GamepadAxis::LeftTrigger),
            kTriggerDeadzone);
        const float rightTrigger = ApplyTriggerDeadzone(
            input.GetGamepadAxis(pad, Input::GamepadAxis::RightTrigger),
            kTriggerDeadzone);

        SceneViewGamepadInput result;
        result.SpeedMultiplier = ResolveSpeedMultiplier(input, pad, fastMoveMultiplier);
        const bool hoverPreviewHeld = leftTrigger >= kTriggerPressThreshold;
        const bool toggleSelectionHeld = (rightTrigger >= kTriggerPressThreshold) ||
                                         input.IsGamepadButtonDown(pad, Input::GamepadButton::B);
        const float verticalAxis = (input.IsGamepadButtonDown(pad, Input::GamepadButton::Y) ? 1.0f : 0.0f) -
                                   (input.IsGamepadButtonDown(pad, Input::GamepadButton::A) ? 1.0f : 0.0f);

        if (fixedViewControls)
        {
            result.PanAxes = leftStick;
            result.ZoomAxis = std::clamp(verticalAxis + rightStick.y, -1.0f, 1.0f);
            result.HasCameraMotion = (result.PanAxes.x != 0.0f || result.PanAxes.y != 0.0f || result.ZoomAxis != 0.0f);
        }
        else
        {
            result.MoveInput = Mathematics::Vector3(leftStick.x, verticalAxis, leftStick.y);
            const float effectiveSensitivity =
                (std::isfinite(lookSensitivity) && lookSensitivity > 0.0f) ? lookSensitivity : kDefaultLookSensitivity;
            const float lookScale = std::clamp(effectiveSensitivity / kDefaultLookSensitivity,
                                               kMinLookScale, kMaxLookScale);
            // Left-handed yaw decreases when turning right; ApplyLookDelta subtracts pitch delta so negative pitches up.
            result.LookYawDeltaDeg = -rightStick.x * (kBaseYawSpeedDegPerSec * lookScale) * deltaSeconds;
            result.LookPitchDeltaDeg =
                rightStick.y * (invertY ? 1.0f : -1.0f) * (kBasePitchSpeedDegPerSec * lookScale) * deltaSeconds;
            result.HasCameraMotion = (result.MoveInput.LengthSquared() > 0.0f ||
                                      result.LookYawDeltaDeg != 0.0f ||
                                      result.LookPitchDeltaDeg != 0.0f);
        }

        result.HoverPreviewHeld = hoverPreviewHeld;
        result.ToggleSelectionHeld = toggleSelectionHeld;
        result.Active = result.HasCameraMotion || result.HoverPreviewHeld;

        if (result.Active)
            return result;
    }

    return {};
}

} // namespace GameEngine
