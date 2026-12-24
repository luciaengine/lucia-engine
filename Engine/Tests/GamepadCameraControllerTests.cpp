// The gamepad fly camera: default first-person camera in Play Mode and standalone Player when a game has no scripts.
#include "AssetCore/GUID.h"
#include "Components/GameLogicGraphRef.h"
#include "Components/Rendering/Camera.h"
#include "Components/Transform.h"
#include "ECS/Components.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECSModules/Rendering/Systems/GamepadCameraControllerSystem.h"
#include "Input/GamepadCodes.h"
#include "Input/InputScriptApi.h"
#include "Input/InputSystem.h"
#include "Input/KeyCodes.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "NativeScripting/UserSystemRegistry.h"

#include <gtest/gtest.h>

using namespace GameEngine;
using GameEngine::Engine::Renderer::GamepadCameraControllerSystem;
using GameEngine::Input::GamepadAxis;
using GameEngine::Mathematics::Quaternion;
using GameEngine::Mathematics::Vector3;

namespace
{

constexpr int kFirstPad = 0;
constexpr float kFrameSeconds = 0.1f;

// A camera at the origin that looks along +Z, and the first pad connected with one axis held.
class GamepadCameraControllerTests : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        m_Camera = m_World.CreateEntity();
        const Components::Transform transform =
            Components::Transform::FromTRS(Mathematics::WorldPosition{}, Quaternion{}, Vector3{1.0f, 1.0f, 1.0f});
        m_World.AddComponentImmediate(m_Camera, transform);
        m_World.AddComponentImmediate(m_Camera, Components::WorldTransform{});
        m_World.AddComponentImmediate(m_Camera, Components::Camera{});
    }

    void HoldAxisForOneFrame(GamepadAxis axis, float value, int pad = kFirstPad)
    {
        float axes[Input::kGamepadAxisCount] = {};
        axes[static_cast<int>(axis)] = value;
        m_Input.OnGamepadState(pad, axes, Input::kGamepadAxisCount, /*connected=*/true);
        m_System.Update(m_World, kFrameSeconds);
    }

    const Components::Transform& CameraTransform() { return *m_World.GetComponent<Components::Transform>(m_Camera); }

    Input::InputSystem m_Input;
    GamepadCameraControllerSystem m_System{&m_Input};
    ECS::World m_World;
    ECS::EntityHandle m_Camera;
};

TEST_F(GamepadCameraControllerTests, LeftStickPushedUpMovesTheCameraForward)
{
    HoldAxisForOneFrame(GamepadAxis::LeftY, 1.0f);

    const Mathematics::WorldPosition position = CameraTransform().GetPosition();
    EXPECT_GT(position.Z, 0.0);
    EXPECT_DOUBLE_EQ(position.X, 0.0);
    EXPECT_DOUBLE_EQ(position.Y, 0.0);
}

// The fly camera's look is direct: a right stick pushed up tilts the view up.
TEST_F(GamepadCameraControllerTests, RightStickPushedUpTiltsTheViewUp)
{
    HoldAxisForOneFrame(GamepadAxis::RightY, 1.0f);

    const Vector3 forward = CameraTransform().GetRotation().Rotate(Vector3{0.0f, 0.0f, 1.0f});
    EXPECT_GT(forward.y, 0.0f);
    EXPECT_NEAR(forward.x, 0.0f, 1e-6f);
}

TEST_F(GamepadCameraControllerTests, ExternalCameraRotationDoesNotSnapBackOnNextStickInput)
{
    // Initialize internal cached angles with a small stick turn.
    HoldAxisForOneFrame(GamepadAxis::RightX, 0.25f);

    // Simulate mouse look / script writing a 90-degree yaw directly onto the camera Transform.
    constexpr float kHalfPi = 1.57079632679f;
    const Quaternion externalYaw = Quaternion::FromAxisAngle(Vector3{0.0f, 1.0f, 0.0f}, kHalfPi);
    m_World.Query<ECS::Write<Components::Transform>>().Each(
        [&](ECS::EntityHandle entity, Components::Transform& transform)
        {
            if (entity == m_Camera)
                transform = Components::Transform::FromTRS(transform.GetPosition(), externalYaw, transform.GetScale());
        });

    // Next right-stick input must rotate from +90 degrees rather than snapping back near 0 degrees.
    HoldAxisForOneFrame(GamepadAxis::RightX, 0.25f);

    const Vector3 forward = CameraTransform().GetRotation().Rotate(Vector3{0.0f, 0.0f, 1.0f});
    EXPECT_GT(forward.x, 0.9f);
    EXPECT_LT(forward.z, 0.1f);
}

TEST_F(GamepadCameraControllerTests, YieldsWhenSceneHasGameLogicGraph)
{
    Components::GameLogicGraphRef graphRef{};
    graphRef.graphGuid.Set(GUID::Generate());
    const ECS::EntityHandle graphEntity = m_World.CreateEntity();
    m_World.AddComponentImmediate(graphEntity, graphRef);

    HoldAxisForOneFrame(GamepadAxis::LeftY, 1.0f);

    EXPECT_DOUBLE_EQ(CameraTransform().GetPosition().Z, 0.0);
}

TEST_F(GamepadCameraControllerTests, YieldsWhenUserNativeSystemIsRegistered)
{
    struct StubUserSystem final : NativeScripting::IUserSystem
    {
        void OnStart(ECS::World&) override {}
        void OnUpdate(ECS::World&, float) override {}
        void OnDestroy(ECS::World&) override {}
        const char* Name() const override { return "StubUserSystem"; }
    };
    struct ClearGuard
    {
        ~ClearGuard() { NativeScripting::ClearUserSystems(); }
    } clearGuard;

    StubUserSystem stub;
    NativeScripting::SetActiveRegistrationModule("UserScripts");
    ASSERT_TRUE(NativeScripting::RegisterUserSystem(&stub));
    NativeScripting::SetActiveRegistrationModule({});

    HoldAxisForOneFrame(GamepadAxis::LeftY, 1.0f);

    EXPECT_DOUBLE_EQ(CameraTransform().GetPosition().Z, 0.0);
}

TEST_F(GamepadCameraControllerTests, YieldsWhenHasGameScriptsPredicateReturnsTrue)
{
    GamepadCameraControllerSystem system{&m_Input, [](ECS::World&) { return true; }};
    float axes[Input::kGamepadAxisCount] = {};
    axes[static_cast<int>(GamepadAxis::LeftY)] = 1.0f;
    m_Input.OnGamepadState(kFirstPad, axes, Input::kGamepadAxisCount, /*connected=*/true);

    system.Update(m_World, kFrameSeconds);

    EXPECT_DOUBLE_EQ(CameraTransform().GetPosition().Z, 0.0);
}

TEST_F(GamepadCameraControllerTests, SecondConnectedPadDrivesWhenFirstPadIsIdle)
{
    float idle[Input::kGamepadAxisCount] = {};
    m_Input.OnGamepadState(kFirstPad, idle, Input::kGamepadAxisCount, /*connected=*/true);

    HoldAxisForOneFrame(GamepadAxis::LeftY, 1.0f, /*pad=*/1);

    EXPECT_GT(CameraTransform().GetPosition().Z, 0.0);
}

TEST_F(GamepadCameraControllerTests, BumpersAndLeftThumbScaleMoveSpeed)
{
    auto measureDisplacement = [](Input::GamepadButton button, bool pressed)
    {
        Input::InputSystem input;
        GamepadCameraControllerSystem system{&input};
        ECS::World world;
        const ECS::EntityHandle camera = world.CreateEntity();
        world.AddComponentImmediate(
            camera, Components::Transform::FromTRS(Mathematics::WorldPosition{}, Quaternion{}, Vector3{1.0f, 1.0f, 1.0f}));
        world.AddComponentImmediate(camera, Components::WorldTransform{});
        world.AddComponentImmediate(camera, Components::Camera{});
        float axes[Input::kGamepadAxisCount] = {};
        axes[static_cast<int>(GamepadAxis::LeftY)] = 1.0f;
        input.OnGamepadState(kFirstPad, axes, Input::kGamepadAxisCount, /*connected=*/true);
        if (pressed)
            input.OnGamepadButton(kFirstPad, static_cast<int>(button), true);
        system.Update(world, kFrameSeconds);
        return world.GetComponent<Components::Transform>(camera)->GetPosition().Z;
    };

    const double base = measureDisplacement(Input::GamepadButton::RightBumper, false);
    const double fastBumper = measureDisplacement(Input::GamepadButton::RightBumper, true);
    const double fastThumb = measureDisplacement(Input::GamepadButton::LeftThumb, true);
    const double slowBumper = measureDisplacement(Input::GamepadButton::LeftBumper, true);

    EXPECT_GT(base, 0.0);
    EXPECT_NEAR(fastBumper, base * 3.0, 1e-5);
    EXPECT_NEAR(fastThumb, base * 3.0, 1e-5);
    EXPECT_NEAR(slowBumper, base * 0.25, 1e-5);
}

TEST_F(GamepadCameraControllerTests, SkipsDisabledCameraAndMovesActiveCamera)
{
    ECS::World world;
    const ECS::EntityHandle disabledCamera = world.CreateEntity();
    world.AddComponentImmediate(
        disabledCamera,
        Components::Transform::FromTRS(Mathematics::WorldPosition{}, Quaternion{}, Vector3{1.0f, 1.0f, 1.0f}));
    world.AddComponentImmediate(disabledCamera, Components::WorldTransform{});
    world.AddComponentImmediate(disabledCamera, Components::Camera{});
    world.AddComponentImmediate(disabledCamera, ECS::Disabled{});

    const ECS::EntityHandle activeCamera = world.CreateEntity();
    world.AddComponentImmediate(
        activeCamera,
        Components::Transform::FromTRS(Mathematics::WorldPosition{}, Quaternion{}, Vector3{1.0f, 1.0f, 1.0f}));
    world.AddComponentImmediate(activeCamera, Components::WorldTransform{});
    world.AddComponentImmediate(activeCamera, Components::Camera{});

    float axes[Input::kGamepadAxisCount] = {};
    axes[static_cast<int>(GamepadAxis::LeftY)] = 1.0f;
    m_Input.OnGamepadState(kFirstPad, axes, Input::kGamepadAxisCount, /*connected=*/true);

    m_System.Update(world, kFrameSeconds);

    EXPECT_DOUBLE_EQ(world.GetComponent<Components::Transform>(disabledCamera)->GetPosition().Z, 0.0);
    EXPECT_GT(world.GetComponent<Components::Transform>(activeCamera)->GetPosition().Z, 0.0);
}

TEST_F(GamepadCameraControllerTests, ClickInsidePlaySurfaceLocksPointerAndMouseDeltaSteersCamera)
{
    m_Input.SetPlaySurface({800.0f, 600.0f}, 1.0f);
    m_Input.OnMouseMove({400.0f, 300.0f});
    m_Input.OnMouseButton(Input::kMouseButton_Left, true, 0);
    m_Input.Update(kFrameSeconds);

    m_System.Update(m_World, kFrameSeconds);
    EXPECT_EQ(m_Input.GetPointerLockState(), Input::PointerLockState::Pending);

    // Host grants pointer lock; first move after lock sets the baseline, second move accumulates delta.
    static_cast<Input::IRawInputSink&>(m_Input).OnPointerLock(true);
    m_Input.OnMouseMove({400.0f, 300.0f});
    m_Input.OnMouseMove({450.0f, 270.0f});
    m_Input.Update(kFrameSeconds);

    m_System.Update(m_World, kFrameSeconds);
    const Vector3 forward = CameraTransform().GetRotation().Rotate(Vector3{0.0f, 0.0f, 1.0f});
    EXPECT_GT(forward.x, 0.0f);
    EXPECT_GT(forward.y, 0.0f);

    // Pressing Escape while locked releases the pointer lock request.
    m_Input.OnKey(Input::kKeyCode_Escape, Input::kKeyActionPress, 0);
    m_Input.Update(kFrameSeconds);
    m_System.Update(m_World, kFrameSeconds);
    EXPECT_EQ(m_Input.GetPointerLockState(), Input::PointerLockState::Unlocked);
}

TEST_F(GamepadCameraControllerTests, ClickOutsidePlaySurfaceDoesNotLockPointer)
{
    m_Input.SetPlaySurface({800.0f, 600.0f}, 1.0f);
    m_Input.OnMouseMove({-20.0f, 100.0f});
    m_Input.OnMouseButton(Input::kMouseButton_Left, true, 0);
    m_Input.Update(kFrameSeconds);

    m_System.Update(m_World, kFrameSeconds);
    EXPECT_EQ(m_Input.GetPointerLockState(), Input::PointerLockState::Unlocked);
}

TEST_F(GamepadCameraControllerTests, RightMouseDragLooksWithoutPointerLock)
{
    m_Input.OnMouseMove({200.0f, 200.0f});
    m_Input.OnMouseButton(Input::kMouseButton_Right, true, 0);
    m_Input.OnMouseMove({240.0f, 180.0f});
    m_Input.Update(kFrameSeconds);

    m_System.Update(m_World, kFrameSeconds);
    EXPECT_EQ(m_Input.GetPointerLockState(), Input::PointerLockState::Unlocked);
    const Vector3 forward = CameraTransform().GetRotation().Rotate(Vector3{0.0f, 0.0f, 1.0f});
    EXPECT_GT(forward.x, 0.0f);
    EXPECT_GT(forward.y, 0.0f);
}

TEST_F(GamepadCameraControllerTests, KeyboardWasdAndShiftFlyCameraWithoutGamepad)
{
    auto measureMove = [](bool holdShift)
    {
        Input::InputSystem input;
        GamepadCameraControllerSystem system{&input};
        ECS::World world;
        const ECS::EntityHandle camera = world.CreateEntity();
        world.AddComponentImmediate(
            camera, Components::Transform::FromTRS(Mathematics::WorldPosition{}, Quaternion{}, Vector3{1.0f, 1.0f, 1.0f}));
        world.AddComponentImmediate(camera, Components::WorldTransform{});
        world.AddComponentImmediate(camera, Components::Camera{});
        input.OnKey(Input::kKeyCode_W, Input::kKeyActionPress, 0);
        input.OnKey(Input::kKeyCode_E, Input::kKeyActionPress, 0);
        if (holdShift)
            input.OnKey(Input::kKeyCode_LeftShift, Input::kKeyActionPress, Input::kModShift);
        input.Update(kFrameSeconds);
        system.Update(world, kFrameSeconds);
        return world.GetComponent<Components::Transform>(camera)->GetPosition();
    };

    const Mathematics::WorldPosition normal = measureMove(false);
    const Mathematics::WorldPosition fast = measureMove(true);

    EXPECT_GT(normal.Z, 0.0);
    EXPECT_GT(normal.Y, 0.0);
    EXPECT_NEAR(fast.Z, normal.Z * 3.0, 1e-5);
    EXPECT_NEAR(fast.Y, normal.Y * 3.0, 1e-5);
}

TEST_F(GamepadCameraControllerTests, YieldingToScriptsUnlocksPointerAndIgnoresMouseAndKeyboard)
{
    bool hasScripts = false;
    GamepadCameraControllerSystem system{&m_Input, [&](ECS::World&) { return hasScripts; }};

    m_Input.SetPlaySurface({800.0f, 600.0f}, 1.0f);
    m_Input.OnMouseMove({400.0f, 300.0f});
    m_Input.OnMouseButton(Input::kMouseButton_Left, true, 0);
    m_Input.Update(kFrameSeconds);
    system.Update(m_World, kFrameSeconds);
    ASSERT_EQ(m_Input.GetPointerLockState(), Input::PointerLockState::Pending);

    hasScripts = true;
    static_cast<Input::IRawInputSink&>(m_Input).OnPointerLock(true);
    m_Input.OnMouseMove({400.0f, 300.0f});
    m_Input.OnMouseMove({480.0f, 260.0f});
    m_Input.OnKey(Input::kKeyCode_W, Input::kKeyActionPress, 0);
    m_Input.Update(kFrameSeconds);
    system.Update(m_World, kFrameSeconds);

    EXPECT_EQ(m_Input.GetPointerLockState(), Input::PointerLockState::Unlocked);
    EXPECT_DOUBLE_EQ(CameraTransform().GetPosition().Z, 0.0);
    const Vector3 forward = CameraTransform().GetRotation().Rotate(Vector3{0.0f, 0.0f, 1.0f});
    EXPECT_NEAR(forward.x, 0.0f, 1e-6f);
    EXPECT_NEAR(forward.y, 0.0f, 1e-6f);
}

} // namespace
