// Controller (gamepad) navigation for the Scene View: deadzone and response curve mapping, free 3D fly and look
// signs, speed modifiers, fixed-axis/2D pan and zoom mapping, and SceneViewport::Tick gating.

#include <gtest/gtest.h>

#include "Editor/Settings/SceneViewSettings.h"
#include "EditorInputActions.h"
#include "Input/GamepadCodes.h"
#include "Input/InputSystem.h"
#include "Input/KeyCodes.h"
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

TEST(SceneViewGamepadNavigationTests, FreeViewMapsSticksAndFaceButtonsWithSceneViewSigns)
{
    InputSystem input;

    SetSingleAxis(input, 0, GamepadAxis::LeftY, 1.0f);
    EXPECT_TRUE(SampleFree(input).Active);
    EXPECT_GT(SampleFree(input).MoveInput.z, 0.99f);

    SetSingleAxis(input, 0, GamepadAxis::LeftX, 1.0f);
    EXPECT_GT(SampleFree(input).MoveInput.x, 0.99f);

    // Triggers no longer drive vertical movement.
    SetSingleAxis(input, 0, GamepadAxis::RightTrigger, 1.0f);
    EXPECT_FLOAT_EQ(SampleFree(input).MoveInput.y, 0.0f);

    SetSingleAxis(input, 0, GamepadAxis::LeftTrigger, 1.0f);
    EXPECT_FLOAT_EQ(SampleFree(input).MoveInput.y, 0.0f);

    // Y moves up, A moves down, and holding both cancels.
    SetSingleAxis(input, 0, GamepadAxis::LeftTrigger, 0.0f);
    input.OnGamepadButton(0, static_cast<int>(GamepadButton::Y), true);
    EXPECT_TRUE(SampleFree(input).Active);
    EXPECT_GT(SampleFree(input).MoveInput.y, 0.99f);

    input.OnGamepadButton(0, static_cast<int>(GamepadButton::A), true);
    EXPECT_FLOAT_EQ(SampleFree(input).MoveInput.y, 0.0f);

    input.OnGamepadButton(0, static_cast<int>(GamepadButton::Y), false);
    EXPECT_TRUE(SampleFree(input).Active);
    EXPECT_LT(SampleFree(input).MoveInput.y, -0.99f);
    input.OnGamepadButton(0, static_cast<int>(GamepadButton::A), false);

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
    EXPECT_FLOAT_EQ(SampleFree(input).SpeedMultiplier, 2.0f);

    input.OnGamepadButton(0, static_cast<int>(GamepadButton::RightBumper), true);
    EXPECT_FLOAT_EQ(SampleFree(input).SpeedMultiplier, kFastMultiplier * 2.0f);

    input.OnGamepadButton(0, static_cast<int>(GamepadButton::LeftBumper), true);
    EXPECT_FLOAT_EQ(SampleFree(input).SpeedMultiplier, 2.0f);

    input.OnGamepadButton(0, static_cast<int>(GamepadButton::RightBumper), false);
    EXPECT_FLOAT_EQ(SampleFree(input).SpeedMultiplier, 0.5f);

    input.OnGamepadButton(0, static_cast<int>(GamepadButton::LeftBumper), false);
    input.OnGamepadButton(0, static_cast<int>(GamepadButton::LeftThumb), true);
    EXPECT_FLOAT_EQ(SampleFree(input).SpeedMultiplier, kFastMultiplier * 2.0f);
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

TEST(SceneViewGamepadNavigationTests, FixedViewMapsLeftStickToPanAndFaceButtonsOrRightStickToZoom)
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

    float idle[GameEngine::Input::kGamepadAxisCount] = {};
    SetPadAxes(input, 0, idle);

    input.OnGamepadButton(0, static_cast<int>(GamepadButton::Y), true);
    EXPECT_GT(SampleFixed(input).ZoomAxis, 0.99f);

    input.OnGamepadButton(0, static_cast<int>(GamepadButton::Y), false);
    input.OnGamepadButton(0, static_cast<int>(GamepadButton::A), true);
    EXPECT_LT(SampleFixed(input).ZoomAxis, -0.99f);

    input.OnGamepadButton(0, static_cast<int>(GamepadButton::A), false);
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
    SetPadAxes(input, 0, axes);
    input.OnGamepadButton(0, static_cast<int>(GamepadButton::Y), true);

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

    // Old X/A bindings no longer trigger hover preview or selection toggle.
    input.OnGamepadButton(0, static_cast<int>(GamepadButton::X), true);
    input.OnGamepadButton(0, static_cast<int>(GamepadButton::A), true);
    EXPECT_FALSE(SampleFree(input).HoverPreviewHeld);
    EXPECT_FALSE(SampleFree(input).ToggleSelectionHeld);
    input.OnGamepadButton(0, static_cast<int>(GamepadButton::X), false);
    input.OnGamepadButton(0, static_cast<int>(GamepadButton::A), false);

    // LeftTrigger below press threshold stays inactive.
    SetSingleAxis(input, 0, GamepadAxis::LeftTrigger, 0.20f);
    EXPECT_FALSE(SampleFree(input).Active);
    EXPECT_FALSE(SampleFree(input).HoverPreviewHeld);

    // LeftTrigger at/above press threshold activates hover preview without camera motion.
    SetSingleAxis(input, 0, GamepadAxis::LeftTrigger, 0.5f);
    const SceneViewGamepadInput hoverOnly = SampleFree(input);
    EXPECT_TRUE(hoverOnly.Active);
    EXPECT_TRUE(hoverOnly.HoverPreviewHeld);
    EXPECT_FALSE(hoverOnly.HasCameraMotion);
    EXPECT_FALSE(hoverOnly.ToggleSelectionHeld);

    // RightTrigger above press threshold sets ToggleSelectionHeld.
    float bothTriggers[GameEngine::Input::kGamepadAxisCount] = {};
    bothTriggers[static_cast<int>(GamepadAxis::LeftTrigger)] = 1.0f;
    bothTriggers[static_cast<int>(GamepadAxis::RightTrigger)] = 0.5f;
    SetPadAxes(input, 0, bothTriggers);
    const SceneViewGamepadInput hoverAndRt = SampleFree(input);
    EXPECT_TRUE(hoverAndRt.HoverPreviewHeld);
    EXPECT_TRUE(hoverAndRt.ToggleSelectionHeld);

    // B also sets ToggleSelectionHeld when RightTrigger is released.
    SetSingleAxis(input, 0, GamepadAxis::LeftTrigger, 1.0f);
    input.OnGamepadButton(0, static_cast<int>(GamepadButton::B), true);
    const SceneViewGamepadInput hoverAndB = SampleFree(input);
    EXPECT_TRUE(hoverAndB.HoverPreviewHeld);
    EXPECT_TRUE(hoverAndB.ToggleSelectionHeld);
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
    SetSingleAxis(input, 0, GamepadAxis::LeftTrigger, 1.0f);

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

    // Pulling RightTrigger toggles selection once at viewport center without clearing on miss.
    float bothTriggers[GameEngine::Input::kGamepadAxisCount] = {};
    bothTriggers[static_cast<int>(GamepadAxis::LeftTrigger)] = 1.0f;
    bothTriggers[static_cast<int>(GamepadAxis::RightTrigger)] = 1.0f;
    SetPadAxes(input, 0, bothTriggers);
    record = {};
    pane.Tick(kFrameSeconds, &input, /*consumeInput=*/true, /*allowGamepad=*/true);
    EXPECT_EQ(record.PickCalls, 1);
    EXPECT_TRUE(record.LastPickEvent.ctrl);
    EXPECT_FALSE(record.LastPickClearOnMiss);
    EXPECT_FLOAT_EQ(record.LastPickEvent.viewX, 400.0f);
    EXPECT_FLOAT_EQ(record.LastPickEvent.viewY, 300.0f);

    // Keeping RightTrigger held does not fire another toggle.
    record = {};
    pane.Tick(kFrameSeconds, &input, /*consumeInput=*/true, /*allowGamepad=*/true);
    EXPECT_EQ(record.PickCalls, 0);

    // Releasing and pulling RightTrigger again fires a second toggle.
    SetSingleAxis(input, 0, GamepadAxis::LeftTrigger, 1.0f);
    pane.Tick(kFrameSeconds, &input, /*consumeInput=*/true, /*allowGamepad=*/true);
    SetPadAxes(input, 0, bothTriggers);
    record = {};
    pane.Tick(kFrameSeconds, &input, /*consumeInput=*/true, /*allowGamepad=*/true);
    EXPECT_EQ(record.PickCalls, 1);

    // Releasing RightTrigger and pressing B also fires a toggle on its rising edge.
    SetSingleAxis(input, 0, GamepadAxis::LeftTrigger, 1.0f);
    pane.Tick(kFrameSeconds, &input, /*consumeInput=*/true, /*allowGamepad=*/true);
    input.OnGamepadButton(0, static_cast<int>(GamepadButton::B), true);
    record = {};
    pane.Tick(kFrameSeconds, &input, /*consumeInput=*/true, /*allowGamepad=*/true);
    EXPECT_EQ(record.PickCalls, 1);
    input.OnGamepadButton(0, static_cast<int>(GamepadButton::B), false);

    // Releasing LeftTrigger hides the center dot, clears hover, and hides the pill.
    SetSingleAxis(input, 0, GamepadAxis::LeftTrigger, 0.0f);
    record = {};
    EXPECT_FALSE(pane.Tick(kFrameSeconds, &input, /*consumeInput=*/true, /*allowGamepad=*/true));
    EXPECT_TRUE(reticle->HasClass("hidden"));
    EXPECT_EQ(record.ClearHoverCalls, 1);
    pane.UpdateHoverPill();
    EXPECT_FLOAT_EQ(pill->Style().Get(GameEngine::Style::Opacity).value_or(-1.0f), 0.0f);

    GameEngine::Editor::TestStubs::OverlayHoverText().clear();
}

TEST(SceneViewGamepadNavigationTests, KeyboardShiftRampsSpeedToTenTimesOverTwoSecondsAndResetsOnRelease)
{
    SceneViewController* controller = MakeZeroedController();
    SceneViewport pane;
    pane.Bind(SceneViewportBinding{.Controller = controller});
    pane.SetDrivesCamera(true);
    GameEngine::UILayoutAccess::SetLastLayoutRect(pane, 0.0f, 0.0f, 800.0f, 600.0f);

    InputSystem input;
    GameEngine::Input::ActionDesc moveForward{};
    moveForward.id = GameEngine::EditorInput::kSceneViewMoveForward;
    moveForward.isAxis = false;
    moveForward.bindings.push_back({GameEngine::Input::DeviceType::Keyboard, GameEngine::Input::kKeyCode_W, 1.0f});
    input.RegisterAction(GameEngine::EditorInput::kSceneViewContext, moveForward);
    GameEngine::Input::ActionDesc moveFaster{};
    moveFaster.id = GameEngine::EditorInput::kSceneViewMoveFaster;
    moveFaster.isAxis = false;
    moveFaster.bindings.push_back({GameEngine::Input::DeviceType::Keyboard, GameEngine::Input::kKeyCode_LeftShift, 1.0f});
    input.RegisterAction(GameEngine::EditorInput::kSceneViewContext, moveFaster);
    input.PushContext(GameEngine::EditorInput::kSceneViewContext);
    input.OnKey(GameEngine::Input::kKeyCode_W, 1, 0);
    input.OnKey(GameEngine::Input::kKeyCode_LeftShift, 1, 0);
    input.Update(0.0f);

    // Put the camera gesture into RMB-look mode so ReadCameraMotion reads keyboard move actions.
    pane.GetCameraGesture().BeginPress(GameEngine::Input::kMouseButton_Right, GameEngine::Mathematics::Vector2(10, 10),
                                       false, false, false, false);

    auto& record = GameEngine::Editor::TestStubs::CameraTick();
    record = {};
    pane.Tick(0.0f, &input, /*consumeInput=*/true, /*allowGamepad=*/false);
    const float baseFast = GameEngine::Editor::SceneViewSettings::Get().GetFastMoveMultiplier();
    EXPECT_FLOAT_EQ(record.LastSpeedMultiplier, baseFast);

    // Halfway through the 2s ramp.
    record = {};
    pane.Tick(1.0f, &input, /*consumeInput=*/true, /*allowGamepad=*/false);
    EXPECT_NEAR(record.LastSpeedMultiplier, baseFast + (10.0f - baseFast) * 0.5f, 1e-4f);

    // At 2s and beyond, stays capped at 10x.
    record = {};
    pane.Tick(1.0f, &input, /*consumeInput=*/true, /*allowGamepad=*/false);
    EXPECT_FLOAT_EQ(record.LastSpeedMultiplier, 10.0f);
    record = {};
    pane.Tick(5.0f, &input, /*consumeInput=*/true, /*allowGamepad=*/false);
    EXPECT_FLOAT_EQ(record.LastSpeedMultiplier, 10.0f);

    // Releasing Shift resets speed back to 1x and clears the accumulated ramp.
    input.OnKey(GameEngine::Input::kKeyCode_LeftShift, 0, 0);
    input.Update(0.0f);
    record = {};
    pane.Tick(0.1f, &input, /*consumeInput=*/true, /*allowGamepad=*/false);
    EXPECT_FLOAT_EQ(record.LastSpeedMultiplier, 1.0f);

    input.OnKey(GameEngine::Input::kKeyCode_LeftShift, 1, 0);
    input.Update(0.0f);
    record = {};
    pane.Tick(0.0f, &input, /*consumeInput=*/true, /*allowGamepad=*/false);
    EXPECT_FLOAT_EQ(record.LastSpeedMultiplier, baseFast);

    pane.GetCameraGesture().EndPress(GameEngine::Input::kMouseButton_Right);
}

TEST(SceneViewGamepadNavigationTests, ScrollDollyWaitsQuarterSecondThenRampsAndResets)
{
    SceneViewController* controller = MakeZeroedController();
    SceneViewport pane;
    pane.Bind(SceneViewportBinding{.Controller = controller});
    pane.SetDrivesCamera(true);
    GameEngine::UILayoutAccess::SetLastLayoutRect(pane, 0.0f, 0.0f, 800.0f, 600.0f);

    InputSystem input;
    auto& record = GameEngine::Editor::TestStubs::CameraTick();

    auto sendScroll = [&](float scrollY) {
        GameEngine::UIEvent ev(GameEngine::kEventScroll);
        ev.ScrollY = scrollY;
        ev.X = 400.0f;
        ev.Y = 300.0f;
        pane.DispatchEvent(ev);
    };

    // First scroll event establishes baseline 1.0x speed.
    record = {};
    sendScroll(1.0f);
    ASSERT_EQ(record.DollyCalls, 1);
    const float baseDelta = record.LastDollyDelta;
    ASSERT_NE(baseDelta, 0.0f);

    // Within the initial 0.25s delay, speed stays strictly at 1.0x.
    pane.Tick(0.15f, &input, /*consumeInput=*/true, /*allowGamepad=*/false);
    record = {};
    sendScroll(1.0f);
    EXPECT_FLOAT_EQ(record.LastDollyDelta, baseDelta);

    pane.Tick(0.10f, &input, /*consumeInput=*/true, /*allowGamepad=*/false);
    record = {};
    sendScroll(1.0f);
    EXPECT_FLOAT_EQ(record.LastDollyDelta, baseDelta);

    // After 0.25s delay, 1.0s more reaches halfway (1.75x = 1.0 + 1.5 * 0.5).
    for (int i = 0; i < 4; ++i)
    {
        pane.Tick(0.25f, &input, /*consumeInput=*/true, /*allowGamepad=*/false);
        record = {};
        sendScroll(1.0f);
    }
    EXPECT_NEAR(record.LastDollyDelta / baseDelta, 1.75f, 1e-4f);

    // 1.0s more reaches the 2.5x cap and stays capped.
    for (int i = 0; i < 5; ++i)
    {
        pane.Tick(0.25f, &input, /*consumeInput=*/true, /*allowGamepad=*/false);
        record = {};
        sendScroll(1.0f);
    }
    EXPECT_NEAR(record.LastDollyDelta / baseDelta, 2.5f, 1e-4f);

    // Reversing direction immediately resets back to 1.0x and restarts the 0.25s delay.
    pane.Tick(0.10f, &input, /*consumeInput=*/true, /*allowGamepad=*/false);
    record = {};
    sendScroll(-1.0f);
    EXPECT_FLOAT_EQ(record.LastDollyDelta, -baseDelta);
    pane.Tick(0.20f, &input, /*consumeInput=*/true, /*allowGamepad=*/false);
    record = {};
    sendScroll(-1.0f);
    EXPECT_FLOAT_EQ(record.LastDollyDelta, -baseDelta);

    // Pausing longer than 0.35s resets back to 1.0x even in the same direction.
    pane.Tick(0.20f, &input, /*consumeInput=*/true, /*allowGamepad=*/false);
    record = {};
    sendScroll(-1.0f);
    EXPECT_GT(std::abs(record.LastDollyDelta), std::abs(baseDelta));
    pane.Tick(0.40f, &input, /*consumeInput=*/true, /*allowGamepad=*/false);
    record = {};
    sendScroll(-1.0f);
    EXPECT_FLOAT_EQ(record.LastDollyDelta, -baseDelta);
}

TEST(SceneViewGamepadNavigationTests, GamepadDollyWaitsQuarterSecondThenRampsToCap)
{
    SceneViewController* controller = MakeZeroedController(SceneViewController::FixedViewOrientation::Top);

    SceneViewport pane;
    pane.Bind(SceneViewportBinding{.Controller = controller});
    pane.SetDrivesCamera(true);
    GameEngine::UILayoutAccess::SetLastLayoutRect(pane, 0.0f, 0.0f, 800.0f, 600.0f);

    InputSystem input;
    float axes[GameEngine::Input::kGamepadAxisCount] = {};
    SetPadAxes(input, 0, axes);
    input.OnGamepadButton(0, static_cast<int>(GamepadButton::Y), true);

    auto& record = GameEngine::Editor::TestStubs::CameraTick();
    record = {};
    pane.Tick(0.10f, &input, /*consumeInput=*/true, /*allowGamepad=*/true);
    ASSERT_EQ(record.DollyCalls, 1);
    const float basePerSec = record.LastDollyDelta / 0.10f;

    // Still inside 0.25s delay (total 0.15s held after start tick).
    record = {};
    pane.Tick(0.15f, &input, /*consumeInput=*/true, /*allowGamepad=*/true);
    EXPECT_NEAR(record.LastDollyDelta / 0.15f, basePerSec, 1e-3f);

    // Reaching exact 0.25s hold still holds at 1.0x.
    record = {};
    pane.Tick(0.10f, &input, /*consumeInput=*/true, /*allowGamepad=*/true);
    EXPECT_NEAR(record.LastDollyDelta / 0.10f, basePerSec, 1e-3f);

    // 1.0s past delay (total 1.25s held): halfway up the ramp at 1.75x.
    for (int i = 0; i < 4; ++i)
    {
        record = {};
        pane.Tick(0.25f, &input, /*consumeInput=*/true, /*allowGamepad=*/true);
    }
    EXPECT_NEAR((record.LastDollyDelta / 0.25f) / basePerSec, 1.75f, 1e-3f);

    // Past 2.25s total, clamped to 2.5x.
    for (int i = 0; i < 6; ++i)
    {
        record = {};
        pane.Tick(0.25f, &input, /*consumeInput=*/true, /*allowGamepad=*/true);
    }
    EXPECT_NEAR((record.LastDollyDelta / 0.25f) / basePerSec, 2.5f, 1e-3f);
}

} // namespace
