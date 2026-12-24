#pragma once

#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"

namespace GameEngine::Input
{
class InputSystem;
}

namespace GameEngine
{

/// Camera navigation sampled from the first connected gamepad with active stick or trigger input.
struct SceneViewGamepadInput
{
    // Free 3D fly movement: local right (x), world vertical (y), forward (z), each in [-1, 1].
    Mathematics::Vector3 MoveInput;
    // Degrees to add to SceneViewCameraGesture::YawDeg and subtract from PitchDeg this frame.
    float LookYawDeltaDeg = 0.0f;
    float LookPitchDeltaDeg = 0.0f;
    // Fixed-axis / 2D pan stick axes: right (x) and up (y), each in [-1, 1].
    Mathematics::Vector2 PanAxes;
    // Fixed-axis / 2D zoom axis: +1 zooms in, -1 zooms out.
    float ZoomAxis = 0.0f;
    // Movement speed multiplier from bumper/thumbstick modifiers.
    float SpeedMultiplier = 1.0f;
    bool HasCameraMotion = false;
    bool HoverPreviewHeld = false;
    bool ToggleSelectionHeld = false;
    bool Active = false;
};

/// Reads connected gamepad slots and maps sticks, triggers, and speed modifiers to Scene View camera input.
SceneViewGamepadInput SampleSceneViewGamepadNavigation(const Input::InputSystem& input,
                                                       float deltaSeconds,
                                                       bool fixedViewControls,
                                                       float lookSensitivity,
                                                       bool invertY,
                                                       float fastMoveMultiplier);

} // namespace GameEngine
