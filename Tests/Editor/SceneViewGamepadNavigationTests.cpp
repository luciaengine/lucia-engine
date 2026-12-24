// Controller (gamepad) navigation for the Scene View: deadzone and response curve mapping, free 3D fly and look
// signs, speed modifiers, fixed-axis/2D pan and zoom mapping, and SceneViewport::Tick gating.

#include <gtest/gtest.h>

#include "Input/GamepadCodes.h"
#include "Input/InputSystem.h"
#include "SceneView/SceneViewController.h"
#include "SceneView/SceneViewport/SceneViewGamepadNavigation.h"
#include "SceneView/SceneViewport/SceneViewHoverPill.h"
#include "SceneView/SceneViewport/SceneViewport.h"
#include "SceneView/SceneViewport/SceneViewportBinding.h"
#include "Types/StringId.h"
#include "UI/Internal/LayoutAccess.h"
#include "UI/StyleProperties.h"

#include "SceneViewportLeafStubs.h"

#include <algorithm>
#include <cstddef>
#include <limits>

namespace
{
using GameEngine::SceneViewController;
using GameEngine::SceneViewGamepadInput;
using GameEngine::SceneViewport;
using GameEngine::SceneViewportBinding;
using GameEngine::SampleSceneViewGamepadNavigation;
using GameEngine::Input::GamepadAxis;
using GameEngine::Input::GamepadButton;
using GameEngine::Input::InputSystem;

constexpr float kFrameSeconds = 0.1f;
constexpr float kLookSensitivity = 0.2f;
constexpr float kFastMultiplier = 3.0f;

void SetPadAxes(InputSystem& input, int pad, const float (&axes)[GameEngine::Input::kGamepadAxisCount])
{
    input.OnGamepadState(pad, axes, GameEngine::Input::kGamepadAxisCount, /*connected=*/true);
}

void SetSingleAxis(InputSystem& input, int pad, GamepadAxis axis, float value)
{
    float axes[GameEngine::Input::kGamepadAxisCount] = {};
    axes[static_cast<int>(axis)] = value;
    SetPadAxes(input, pad, axes);
}

SceneViewController* MakeZeroedController(
    SceneViewController::FixedViewOrientation orientation = SceneViewController::FixedViewOrientation::Free)
{
    alignas(SceneViewController) static std::byte s_Storage[2][sizeof(SceneViewController)] = {};
    const bool fixed = orientation != SceneViewController::FixedViewOrientation::Free;
    auto* controller = reinterpret_cast<SceneViewController*>(s_Storage[fixed ? 1 : 0]);
    std::fill_n(reinterpret_cast<std::byte*>(controller), sizeof(SceneViewController), std::byte{0});
    controller->SetFixedViewOrientation(orientation);
    return controller;
}

SceneViewGamepadInput SampleFree(const InputSystem& input, bool invertY = false, float sensitivity = kLookSensitivity)
{
    return SampleSceneViewGamepadNavigation(input, kFrameSeconds, /*fixedViewControls=*/false, sensitivity, invertY,
                                            kFastMultiplier);
}

SceneViewGamepadInput SampleFixed(const InputSystem& input)
{
    return SampleSceneViewGamepadNavigation(input, kFrameSeconds, /*fixedViewControls=*/true, kLookSensitivity,
                                            /*invertY=*/false, kFastMultiplier);
}

TEST(SceneViewGamepadNavigationTests, SmallStickNoiseInsideDeadzoneAndNonFiniteValuesAreIgnored)
{
    InputSystem input;
    float axes[GameEngine::Input::kGamepadAxisCount] = {};
    axes[static_cast<int>(GamepadAxis::LeftX)] = 0.08f;
    axes[static_cast<int>(GamepadAxis::LeftY)] = 0.08f;
    axes[static_cast<int>(GamepadAxis::RightX)] = std::numeric_limits<float>::quiet_NaN();
    axes[static_cast<int>(GamepadAxis::RightY)] = 0.1f;
    axes[static_cast<int>(GamepadAxis::LeftTrigger)] = 0.05f;
    axes[static_cast<int>(GamepadAxis::RightTrigger)] = 0.05f;
    SetPadAxes(input, 0, axes);

    const SceneViewGamepadInput free = SampleFree(input);
    EXPECT_FALSE(free.Active);
    EXPECT_FLOAT_EQ(free.MoveInput.LengthSquared(), 0.0f);
    EXPECT_FLOAT_EQ(free.LookYawDeltaDeg, 0.0f);
    EXPECT_FLOAT_EQ(free.LookPitchDeltaDeg, 0.0f);

    const SceneViewGamepadInput fixed = SampleFixed(input);
    EXPECT_FALSE(fixed.Active);
    EXPECT_FLOAT_EQ(fixed.PanAxes.x, 0.0f);
    EXPECT_FLOAT_EQ(fixed.PanAxes.y, 0.0f);
    EXPECT_FLOAT_EQ(fixed.ZoomAxis, 0.0f);
}

TEST(SceneViewGamepadNavigationTests, DiagonalStickIsClampedToUnitMagnitude)
{
    InputSystem input;
    float axes[GameEngine::Input::kGamepadAxisCount] = {};
    axes[static_cast<int>(GamepadAxis::LeftX)] = 1.0f;
    axes[static_cast<int>(GamepadAxis::LeftY)] = 1.0f;
    SetPadAxes(input, 0, axes);

    const SceneViewGamepadInput result = SampleFree(input);
    EXPECT_TRUE(result.Active);
    EXPECT_NEAR(result.MoveInput.Length(), 1.0f, 1e-5f);
    EXPECT_NEAR(result.MoveInput.x, result.MoveInput.z, 1e-5f);
}

TEST(SceneViewGamepadNavigationTests, FreeViewMapsSticksAndTriggersWithSceneViewSigns)
{
    InputSystem input;

    SetSingleAxis(input, 0, GamepadAxis::LeftY, 1.0f);
    EXPECT_TRUE(SampleFree(input).Active);
    EXPECT_GT(SampleFree(input).MoveInput.z, 0.99f);

    SetSingleAxis(input, 0, GamepadAxis::LeftX, 1.0f);
    EXPECT_GT(SampleFree(input).MoveInput.x, 0.99f);

    SetSingleAxis(input, 0, GamepadAxis::RightTrigger, 1.0f);
    EXPECT_GT(SampleFree(input).MoveInput.y, 0.99f);

    SetSingleAxis(input, 0, GamepadAxis::LeftTrigger, 1.0f);
    EXPECT_LT(SampleFree(input).MoveInput.y, -0.99f);

    // Yaw decreases to turn right; ApplyLookDelta subtracts pitch delta so negative pitches up.
    SetSingleAxis(input, 0, GamepadAxis::RightX, 1.0f);
    EXPECT_LT(SampleFree(input).LookYawDeltaDeg, 0.0f);

    SetSingleAxis(input, 0, GamepadAxis::RightY, 1.0f);
    EXPECT_LT(SampleFree(input, /*invertY=*/false).LookPitchDeltaDeg, 0.0f);
    EXPECT_GT(SampleFree(input, /*invertY=*/true).LookPitchDeltaDeg, 0.0f);
}

TEST(SceneViewGamepadNavigationTests, BumpersAndLeftThumbScaleSpeed)
{
    InputSystem input;
    SetSingleAxis(input, 0, GamepadAxis::LeftY, 1.0f);
    EXPECT_FLOAT_EQ(SampleFree(input).SpeedMultiplier, 1.0f);

    input.OnGamepadButton(0, static_cast<int>(GamepadButton::RightBumper), true);
    EXPECT_FLOAT_EQ(SampleFree(input).SpeedMultiplier, kFastMultiplier);

    input.OnGamepadButton(0, static_cast<int>(GamepadButton::LeftBumper), true);
    EXPECT_FLOAT_EQ(SampleFree(input).SpeedMultiplier, 1.0f);

    input.OnGamepadButton(0, static_cast<int>(GamepadButton::RightBumper), false);
    EXPECT_FLOAT_EQ(SampleFree(input).SpeedMultiplier, 0.25f);

    input.OnGamepadButton(0, static_cast<int>(GamepadButton::LeftBumper), false);
    input.OnGamepadButton(0, static_cast<int>(GamepadButton::LeftThumb), true);
    EXPECT_FLOAT_EQ(SampleFree(input).SpeedMultiplier, kFastMultiplier);
}

TEST(SceneViewGamepadNavigationTests, SecondConnectedPadDrivesWhenFirstPadIsIdle)
{
    InputSystem input;
    float idle[GameEngine::Input::kGamepadAxisCount] = {};
    SetPadAxes(input, 0, idle);
    SetSingleAxis(input, 1, GamepadAxis::LeftY, 1.0f);

    const SceneViewGamepadInput result = SampleFree(input);
    EXPECT_TRUE(result.Active);
    EXPECT_GT(result.MoveInput.z, 0.99f);
}

TEST(SceneViewGamepadNavigationTests, FixedViewMapsLeftStickToPanAndTriggersOrRightStickToZoom)
{
    InputSystem input;
    float axes[GameEngine::Input::kGamepadAxisCount] = {};
    axes[static_cast<int>(GamepadAxis::LeftX)] = 1.0f;
    axes[static_cast<int>(GamepadAxis::LeftY)] = -1.0f;
    SetPadAxes(input, 0, axes);

    const SceneViewGamepadInput pan = SampleFixed(input);
    EXPECT_TRUE(pan.Active);
    EXPECT_GT(pan.PanAxes.x, 0.0f);
    EXPECT_LT(pan.PanAxes.y, 0.0f);
    EXPECT_FLOAT_EQ(pan.LookYawDeltaDeg, 0.0f);
    EXPECT_FLOAT_EQ(pan.LookPitchDeltaDeg, 0.0f);
    EXPECT_FLOAT_EQ(pan.MoveInput.LengthSquared(), 0.0f);

    SetSingleAxis(input, 0, GamepadAxis::RightTrigger, 1.0f);
    EXPECT_GT(SampleFixed(input).ZoomAxis, 0.99f);

    SetSingleAxis(input, 0, GamepadAxis::LeftTrigger, 1.0f);
    EXPECT_LT(SampleFixed(input).ZoomAxis, -0.99f);

    SetSingleAxis(input, 0, GamepadAxis::RightY, 1.0f);
    EXPECT_GT(SampleFixed(input).ZoomAxis, 0.99f);
}

TEST(SceneViewGamepadNavigationTests, FreeViewportTickMovesAndLooksWithoutMouseHoldWhenAllowed)
{
    SceneViewController* controller = MakeZeroedController();
    SceneViewport pane;
    pane.Bind(SceneViewportBinding{.Controller = controller});
    pane.SetDrivesCamera(true);
    GameEngine::UILayoutAccess::SetLastLayoutRect(pane, 0.0f, 0.0f, 800.0f, 600.0f);

    InputSystem input;
    float axes[GameEngine::Input::kGamepadAxisCount] = {};
    axes[static_cast<int>(GamepadAxis::LeftY)] = 1.0f;
    axes[static_cast<int>(GamepadAxis::RightX)] = 1.0f;
    axes[static_cast<int>(GamepadAxis::RightY)] = 1.0f;
    SetPadAxes(input, 0, axes);

    auto& record = GameEngine::Editor::TestStubs::CameraTick();
    record = {};
    EXPECT_FALSE(pane.Tick(kFrameSeconds, &input, /*consumeInput=*/true, /*allowGamepad=*/false));
    EXPECT_FLOAT_EQ(record.LastMoveInput.LengthSquared(), 0.0f);
    EXPECT_FLOAT_EQ(pane.GetCameraGesture().YawDeg, 0.0f);

    record = {};
    EXPECT_TRUE(pane.Tick(kFrameSeconds, &input, /*consumeInput=*/true, /*allowGamepad=*/true));
    EXPECT_TRUE(record.LastCameraMoved);
    EXPECT_GT(record.LastMoveInput.z, 0.99f);
    EXPECT_LT(pane.GetCameraGesture().YawDeg, 0.0f);
    EXPECT_GT(pane.GetCameraGesture().PitchDeg, 0.0f);

    // An active mouse drag suppresses gamepad input so the two never fight.
    pane.GetCameraGesture().BeginPress(GameEngine::Input::kMouseButton_Left, GameEngine::Mathematics::Vector2(10, 10),
                                       false, false, false, false);
    const float yawBeforeDrag = pane.GetCameraGesture().YawDeg;
    record = {};
    pane.Tick(kFrameSeconds, &input, /*consumeInput=*/true, /*allowGamepad=*/true);
    EXPECT_FLOAT_EQ(record.LastMoveInput.LengthSquared(), 0.0f);
    EXPECT_FLOAT_EQ(pane.GetCameraGesture().YawDeg, yawBeforeDrag);
    pane.GetCameraGesture().EndPress(GameEngine::Input::kMouseButton_Left);
}

TEST(SceneViewGamepadNavigationTests, FixedViewportTickPansAndDolliesWithExpectedSigns)
{
    SceneViewController* controller = MakeZeroedController(SceneViewController::FixedViewOrientation::Top);
    SceneViewport pane;
    pane.Bind(SceneViewportBinding{.Controller = controller});
    pane.SetDrivesCamera(true);
    GameEngine::UILayoutAccess::SetLastLayoutRect(pane, 0.0f, 0.0f, 800.0f, 600.0f);

    InputSystem input;
    float axes[GameEngine::Input::kGamepadAxisCount] = {};
    axes[static_cast<int>(GamepadAxis::LeftX)] = 1.0f;
    axes[static_cast<int>(GamepadAxis::LeftY)] = 1.0f;
    axes[static_cast<int>(GamepadAxis::RightTrigger)] = 1.0f;
    SetPadAxes(input, 0, axes);

    auto& record = GameEngine::Editor::TestStubs::CameraTick();
    record = {};
    EXPECT_TRUE(pane.Tick(kFrameSeconds, &input, /*consumeInput=*/true, /*allowGamepad=*/true));
    EXPECT_EQ(record.PanCalls, 1);
    EXPECT_LT(record.LastPanDelta.x, 0.0f);
    EXPECT_GT(record.LastPanDelta.y, 0.0f);
    EXPECT_EQ(record.DollyCalls, 1);
    EXPECT_LT(record.LastDollyDelta, 0.0f);
    EXPECT_FLOAT_EQ(record.LastMoveInput.LengthSquared(), 0.0f);
}

TEST(SceneViewGamepadNavigationTests, HoverPreviewButtonActivatesWithoutStickMotionAndExposesToggleButton)
{
    InputSystem input;
    float idle[GameEngine::Input::kGamepadAxisCount] = {};
    SetPadAxes(input, 0, idle);

    EXPECT_FALSE(SampleFree(input).Active);
    EXPECT_FALSE(SampleFree(input).HoverPreviewHeld);
    EXPECT_FALSE(SampleFree(input).ToggleSelectionHeld);

    input.OnGamepadButton(0, static_cast<int>(GamepadButton::X), true);
    const SceneViewGamepadInput hoverOnly = SampleFree(input);
    EXPECT_TRUE(hoverOnly.Active);
    EXPECT_TRUE(hoverOnly.HoverPreviewHeld);
    EXPECT_FALSE(hoverOnly.HasCameraMotion);
    EXPECT_FALSE(hoverOnly.ToggleSelectionHeld);

    input.OnGamepadButton(0, static_cast<int>(GamepadButton::A), true);
    const SceneViewGamepadInput hoverAndToggle = SampleFree(input);
    EXPECT_TRUE(hoverAndToggle.HoverPreviewHeld);
    EXPECT_TRUE(hoverAndToggle.ToggleSelectionHeld);
}

TEST(SceneViewGamepadNavigationTests, HoldingHoverPreviewShowsCenterDotProbesCenterAndTogglesSelectionOnEdge)
{
    SceneViewController* controller = MakeZeroedController();
    SceneViewport pane;
    pane.SetSlot("perspective");
    pane.Bind(SceneViewportBinding{.Controller = controller});
    pane.SetDrivesCamera(true);
    GameEngine::UILayoutAccess::SetLastLayoutRect(pane, 0.0f, 0.0f, 800.0f, 600.0f);

    GameEngine::UIElement* reticle = pane.FindById(GameEngine::HashStringId("SceneViewGamepadReticle"));
    ASSERT_NE(reticle, nullptr);
    EXPECT_TRUE(reticle->HasClass("hidden"));

    auto* pill = dynamic_cast<GameEngine::SceneViewHoverPill*>(
        pane.FindById(GameEngine::HashStringId("SceneViewHoverPill")));
    ASSERT_NE(pill, nullptr);
    GameEngine::Editor::TestStubs::OverlayHoverText() = "Aimed Box";

    InputSystem input;
    float idle[GameEngine::Input::kGamepadAxisCount] = {};
    SetPadAxes(input, 0, idle);
    input.OnGamepadButton(0, static_cast<int>(GamepadButton::X), true);

    auto& record = GameEngine::Editor::TestStubs::CameraTick();
    record = {};
    EXPECT_TRUE(pane.Tick(kFrameSeconds, &input, /*consumeInput=*/true, /*allowGamepad=*/true));
    EXPECT_FALSE(reticle->HasClass("hidden"));
    EXPECT_FALSE(record.LastCameraMoved);
    EXPECT_EQ(record.HoverCalls, 1);
    EXPECT_TRUE(record.LastHoverEvent.forceHover);
    EXPECT_FLOAT_EQ(record.LastHoverEvent.viewX, 400.0f);
    EXPECT_FLOAT_EQ(record.LastHoverEvent.viewY, 300.0f);
    EXPECT_EQ(record.PickCalls, 0);

    EXPECT_FALSE(pane.IsPointerInside());
    pane.UpdateHoverPill();
    EXPECT_FLOAT_EQ(pill->Style().Get(GameEngine::Style::Opacity).value_or(-1.0f), 1.0f);

    // Pressing A toggles selection once at viewport center without clearing on miss.
    input.OnGamepadButton(0, static_cast<int>(GamepadButton::A), true);
    record = {};
    pane.Tick(kFrameSeconds, &input, /*consumeInput=*/true, /*allowGamepad=*/true);
    EXPECT_EQ(record.PickCalls, 1);
    EXPECT_TRUE(record.LastPickEvent.ctrl);
    EXPECT_FALSE(record.LastPickClearOnMiss);
    EXPECT_FLOAT_EQ(record.LastPickEvent.viewX, 400.0f);
    EXPECT_FLOAT_EQ(record.LastPickEvent.viewY, 300.0f);

    // Keeping A held does not fire another toggle.
    record = {};
    pane.Tick(kFrameSeconds, &input, /*consumeInput=*/true, /*allowGamepad=*/true);
    EXPECT_EQ(record.PickCalls, 0);

    // Releasing and pressing A again fires a second toggle.
    input.OnGamepadButton(0, static_cast<int>(GamepadButton::A), false);
    pane.Tick(kFrameSeconds, &input, /*consumeInput=*/true, /*allowGamepad=*/true);
    input.OnGamepadButton(0, static_cast<int>(GamepadButton::A), true);
    record = {};
    pane.Tick(kFrameSeconds, &input, /*consumeInput=*/true, /*allowGamepad=*/true);
    EXPECT_EQ(record.PickCalls, 1);

    // Releasing X hides the center dot, clears hover, and hides the pill.
    input.OnGamepadButton(0, static_cast<int>(GamepadButton::X), false);
    record = {};
    EXPECT_FALSE(pane.Tick(kFrameSeconds, &input, /*consumeInput=*/true, /*allowGamepad=*/true));
    EXPECT_TRUE(reticle->HasClass("hidden"));
    EXPECT_EQ(record.ClearHoverCalls, 1);
    pane.UpdateHoverPill();
    EXPECT_FLOAT_EQ(pill->Style().Get(GameEngine::Style::Opacity).value_or(-1.0f), 0.0f);

    GameEngine::Editor::TestStubs::OverlayHoverText().clear();
}

} // namespace
