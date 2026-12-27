#include "ECSModules/Rendering/Systems/GamepadCameraControllerSystem.h"

#include "Components/GameLogicGraphRef.h"
#include "Components/Rendering/Camera.h"
#include "Components/Transform.h"
#include "Components/TransformDirtyFeed.h"
#include "Core/Engine.h"
#include "ECS/Query.h"
#include "Engine/Rendering/Camera.h"
#include "Input/GamepadCodes.h"
#include "Input/InputSystem.h"
#include "Input/KeyCodes.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "NativeScripting/UserSystemRegistry.h"
#include "Scripting/ManagedSystemBridge.h"
#include "Scripting/ScriptAssemblyStatus.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace GameEngine::Engine::Renderer
{
namespace
{
using GameEngine::Components::Transform;
using GameEngine::Components::WorldTransform;
using GameEngine::Input::GamepadAxis;
using GameEngine::Input::GamepadButton;
using GameEngine::Input::InputSystem;
using GameEngine::Mathematics::Quaternion;
using GameEngine::Mathematics::Vector2;
using GameEngine::Mathematics::Vector3;

constexpr float kMoveStickDeadzone = 0.15f;
constexpr float kMoveStickExponent = 1.25f;
constexpr float kLookStickDeadzone = 0.15f;
constexpr float kLookStickExponent = 1.6f;
constexpr float kTriggerDeadzone = 0.08f;
constexpr float kMoveSpeed = 8.0f;
constexpr float kVerticalSpeed = 6.0f;
constexpr float kFastMoveMultiplier = 3.0f;
constexpr float kSlowMoveMultiplier = 0.25f;
constexpr float kYawSpeedDegrees = 200.0f;
constexpr float kPitchSpeedDegrees = 145.0f;
constexpr float kMouseLookSensitivityDegPerPx = 0.2f;
constexpr float kMoveInputSmoothRate = 14.0f;
constexpr float kPitchLimitDegrees = 89.0f;
constexpr float kPi = 3.1415926535f;
constexpr float kDegToRad = kPi / 180.0f;

float SanitizeAxis(float value)
{
    return std::isfinite(value) ? value : 0.0f;
}

float SmoothToward(float current, float target, float rate, float deltaTime)
{
    if (deltaTime <= 0.0f)
        return target;
    const float alpha = 1.0f - std::exp(-rate * deltaTime);
    return current + (target - current) * alpha;
}

Vector2 ApplyRadialDeadzone(float x, float y, float deadzone, float exponent)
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
    return Vector2(x * invMag * scaled, y * invMag * scaled);
}

float ApplyTriggerDeadzone(float value, float deadzone)
{
    value = Math::Clamp01(SanitizeAxis(value));
    if (value <= deadzone)
        return 0.0f;
    return (value - deadzone) / (1.0f - deadzone);
}

float ResolveSpeedMultiplier(const InputSystem& input, int pad)
{
    const bool fastHeld = input.IsGamepadButtonDown(pad, GamepadButton::RightBumper) ||
                          input.IsGamepadButtonDown(pad, GamepadButton::LeftThumb);
    const bool slowHeld = input.IsGamepadButtonDown(pad, GamepadButton::LeftBumper);
    if (fastHeld && !slowHeld)
        return kFastMoveMultiplier;
    if (slowHeld && !fastHeld)
        return kSlowMoveMultiplier;
    return 1.0f;
}

bool IsPointInPlaySurface(const InputSystem& input, const std::optional<Vector2>& pressPosition)
{
    const Vector2 playSize = input.GetPlaySurfaceSize();
    if (playSize.x > 0.0f && playSize.y > 0.0f)
    {
        if (!pressPosition.has_value() && !input.IsPointerInWindow())
            return false;
        const Vector2 p = pressPosition.value_or(input.GetMousePosition());
        return p.x >= 0.0f && p.x <= playSize.x && p.y >= 0.0f && p.y <= playSize.y;
    }
    return input.IsPointerInWindow();
}

bool WorldOrProjectHasGameScripts(ECS::World& world)
{
    if (HasNativeAotScriptsLoaded())
        return true;

    EngineCore& engine = EngineCore::GetInstance();
    if (engine.HasScriptManagerForTests())
    {
        const ScriptAssemblyStatus status = engine.GetScriptManager().GetScriptAssemblyStatus();
        if (status.State == ScriptAssemblyState::Loaded && status.TypeCount > 0)
            return true;
    }

    for (const NativeScripting::UserSystemEntry& entry : NativeScripting::GetUserSystems())
    {
        if (entry.System != nullptr && (entry.ModuleId.empty() || entry.ModuleId == "UserScripts"))
            return true;
    }

    bool hasGraph = false;
    world.Query<ECS::Read<Components::GameLogicGraphRef>>().Each(
        [&](const Components::GameLogicGraphRef& ref)
        {
            if (!ref.graphGuid.IsNull())
                hasGraph = true;
        });
    return hasGraph;
}

void ExtractYawPitch(const Quaternion& rotation, float& yawRadians, float& pitchRadians)
{
    const Vector3 forward = rotation.Rotate(Vector3{0.0f, 0.0f, 1.0f});
    pitchRadians = -std::asin(std::clamp(forward.y, -1.0f, 1.0f));
    yawRadians = std::atan2(forward.x, forward.z);
}

Quaternion RotationFromYawPitch(float yawRadians, float pitchRadians)
{
    const Quaternion yaw = Quaternion::FromAxisAngle(Vector3{0.0f, 1.0f, 0.0f}, yawRadians);
    const Quaternion pitch = Quaternion::FromAxisAngle(Vector3{1.0f, 0.0f, 0.0f}, pitchRadians);
    return yaw * pitch;
}

} // namespace

void GamepadCameraControllerSystem::ResetState()
{
    m_SmoothedMoveX = 0.0f;
    m_SmoothedMoveY = 0.0f;
    m_SmoothedMoveZ = 0.0f;
    m_OrientationInitialized = false;
    m_LastAppliedRotation = Quaternion{};
    m_LastCameraEntity = {};
}

void GamepadCameraControllerSystem::ReleasePointerLockIfOwned(InputSystem* input)
{
    if (!m_RequestedPointerLock)
        return;
    if (input)
        input->UnlockPointer();
    m_RequestedPointerLock = false;
}

void GamepadCameraControllerSystem::Update(ECS::World& world, float32 deltaTime)
{
    InputSystem* input = m_InputSystem ? m_InputSystem : EngineCore::GetInstance().GetRuntimeInput();

    // Yield before polling any input state so scripted games do not pick up stray poll claims.
    const bool hasScripts = m_HasGameScripts ? m_HasGameScripts(world) : WorldOrProjectHasGameScripts(world);
    if (hasScripts)
    {
        ReleasePointerLockIfOwned(input);
        ResetState();
        return;
    }

    if (!input)
    {
        m_RequestedPointerLock = false;
        ResetState();
        return;
    }

    const float dt = std::max(deltaTime, 0.0f);

    float padMoveX = 0.0f;
    float padMoveY = 0.0f;
    float padMoveZ = 0.0f;
    float lookX = 0.0f;
    float lookY = 0.0f;

    int firstConnectedPad = -1;
    int activePad = -1;
    Vector2 activeMoveStick;
    Vector2 activeLookStick;
    float activeMoveY = 0.0f;

    for (int pad = 0; pad < Input::kMaxGamepads; ++pad)
    {
        if (!input->IsGamepadConnected(pad))
            continue;
        if (firstConnectedPad < 0)
            firstConnectedPad = pad;

        const Vector2 moveStick = ApplyRadialDeadzone(
            input->GetGamepadAxis(pad, GamepadAxis::LeftX),
            input->GetGamepadAxis(pad, GamepadAxis::LeftY),
            kMoveStickDeadzone,
            kMoveStickExponent);
        const Vector2 lookStick = ApplyRadialDeadzone(
            input->GetGamepadAxis(pad, GamepadAxis::RightX),
            input->GetGamepadAxis(pad, GamepadAxis::RightY),
            kLookStickDeadzone,
            kLookStickExponent);
        const float leftTrigger = ApplyTriggerDeadzone(
            input->GetGamepadAxis(pad, GamepadAxis::LeftTrigger),
            kTriggerDeadzone);
        const float rightTrigger = ApplyTriggerDeadzone(
            input->GetGamepadAxis(pad, GamepadAxis::RightTrigger),
            kTriggerDeadzone);
        const float vertical = rightTrigger - leftTrigger;

        if (moveStick.x != 0.0f || moveStick.y != 0.0f ||
            lookStick.x != 0.0f || lookStick.y != 0.0f ||
            vertical != 0.0f)
        {
            activePad = pad;
            activeMoveStick = moveStick;
            activeLookStick = lookStick;
            activeMoveY = vertical;
            break;
        }
    }

    if (firstConnectedPad >= 0)
    {
        int chosenPad = activePad;
        if (chosenPad < 0)
            chosenPad = input->IsGamepadConnected(m_ActivePadIndex) ? m_ActivePadIndex : firstConnectedPad;
        m_ActivePadIndex = chosenPad;

        const float padSpeed = ResolveSpeedMultiplier(*input, chosenPad);
        padMoveX = activeMoveStick.x * padSpeed;
        padMoveZ = activeMoveStick.y * padSpeed;
        padMoveY = activeMoveY * padSpeed;
        lookX = activeLookStick.x;
        lookY = activeLookStick.y;
    }

    float kbX = 0.0f;
    float kbY = 0.0f;
    float kbZ = 0.0f;
    if (input->IsKeyDown(Input::kKeyCode_D) || input->IsKeyDown(Input::kKeyCode_Right))
        kbX += 1.0f;
    if (input->IsKeyDown(Input::kKeyCode_A) || input->IsKeyDown(Input::kKeyCode_Left))
        kbX -= 1.0f;
    if (input->IsKeyDown(Input::kKeyCode_W) || input->IsKeyDown(Input::kKeyCode_Up))
        kbZ += 1.0f;
    if (input->IsKeyDown(Input::kKeyCode_S) || input->IsKeyDown(Input::kKeyCode_Down))
        kbZ -= 1.0f;
    if (input->IsKeyDown(Input::kKeyCode_E) || input->IsKeyDown(Input::kKeyCode_Space))
        kbY += 1.0f;
    if (input->IsKeyDown(Input::kKeyCode_Q))
        kbY -= 1.0f;

    const float kbLenSq = kbX * kbX + kbY * kbY + kbZ * kbZ;
    if (kbLenSq > 1.0f)
    {
        const float invLen = 1.0f / std::sqrt(kbLenSq);
        kbX *= invLen;
        kbY *= invLen;
        kbZ *= invLen;
    }
    const bool kbFast = input->IsKeyDown(Input::kKeyCode_LeftShift) || input->IsKeyDown(Input::kKeyCode_RightShift);
    const float kbSpeed = kbFast ? kFastMoveMultiplier : 1.0f;

    const Input::PointerLockState lockState = input->GetPointerLockState();
    const bool leftPressed = input->WasMouseButtonPressed(Input::kMouseButton_Left);
    const bool rightDown = input->IsMouseButtonDown(Input::kMouseButton_Right);
    if (m_RequestedPointerLock && lockState == Input::PointerLockState::Locked &&
        input->WasKeyPressed(Input::kKeyCode_Escape))
    {
        ReleasePointerLockIfOwned(input);
    }
    else if (leftPressed && lockState == Input::PointerLockState::Unlocked &&
             IsPointInPlaySurface(*input, input->GetMouseButtonPressPosition(Input::kMouseButton_Left)))
    {
        input->LockPointer();
        m_RequestedPointerLock = true;
    }

    float mouseYawDeltaRad = 0.0f;
    float mousePitchDeltaRad = 0.0f;
    const bool mouseLookActive =
        (input->GetPointerLockState() == Input::PointerLockState::Locked) ||
        (rightDown && IsPointInPlaySurface(*input, input->GetMouseButtonPressPosition(Input::kMouseButton_Right)));
    if (mouseLookActive)
    {
        const Vector2 mouseDelta = input->GetMouseDelta();
        mouseYawDeltaRad = SanitizeAxis(mouseDelta.x) * kMouseLookSensitivityDegPerPx * kDegToRad;
        // Positive pitch about +X tilts down, so mouse up (negative deltaY) tilts the view up.
        mousePitchDeltaRad = SanitizeAxis(mouseDelta.y) * kMouseLookSensitivityDegPerPx * kDegToRad;
    }

    const float rawMoveX = padMoveX + kbX * kbSpeed;
    const float rawMoveY = padMoveY + kbY * kbSpeed;
    const float rawMoveZ = padMoveZ + kbZ * kbSpeed;

    m_SmoothedMoveX = SmoothToward(m_SmoothedMoveX, rawMoveX, kMoveInputSmoothRate, dt);
    m_SmoothedMoveZ = SmoothToward(m_SmoothedMoveZ, rawMoveZ, kMoveInputSmoothRate, dt);
    m_SmoothedMoveY = SmoothToward(m_SmoothedMoveY, rawMoveY, kMoveInputSmoothRate, dt);

    const float moveX = m_SmoothedMoveX;
    const float moveZ = m_SmoothedMoveZ;
    const float moveY = m_SmoothedMoveY;

    constexpr float kMoveEpsilon = 0.02f;
    constexpr float kMouseLookEpsilon = 1e-6f;
    const bool hasMouseLook =
        (std::abs(mouseYawDeltaRad) > kMouseLookEpsilon || std::abs(mousePitchDeltaRad) > kMouseLookEpsilon);
    const bool hasInput = (std::abs(moveX) > kMoveEpsilon || std::abs(moveZ) > kMoveEpsilon ||
                           std::abs(moveY) > kMoveEpsilon || std::abs(lookX) > kMoveEpsilon ||
                           std::abs(lookY) > kMoveEpsilon || hasMouseLook);
    if (!hasInput || dt <= 0.0f)
        return;

    const std::optional<Camera> activeCamera = FindActiveCamera(world);
    if (!activeCamera)
        return;

    const Transform* transform = world.GetComponent<Transform>(activeCamera->entity);
    if (!transform)
        return;

    const Quaternion currentRotation = transform->GetRotation();
    const float rotationDot =
        std::abs(glm::dot(currentRotation.GetGLM(), m_LastAppliedRotation.GetGLM()));
    if (!m_OrientationInitialized || activeCamera->entity != m_LastCameraEntity || rotationDot < 0.99999f)
    {
        ExtractYawPitch(currentRotation, m_YawRadians, m_PitchRadians);
        m_OrientationInitialized = true;
        m_LastCameraEntity = activeCamera->entity;
    }

    Mathematics::WorldPosition position = transform->GetPosition();
    const Vector3 scale = transform->GetScale();

    m_YawRadians += lookX * kYawSpeedDegrees * kDegToRad * dt + mouseYawDeltaRad;
    // A positive pitch about +X tilts the view down, so a right stick pushed up (+Y) lowers the pitch.
    m_PitchRadians += -lookY * kPitchSpeedDegrees * kDegToRad * dt + mousePitchDeltaRad;
    const float pitchLimit = kPitchLimitDegrees * kDegToRad;
    m_PitchRadians = std::clamp(m_PitchRadians, -pitchLimit, pitchLimit);

    const Quaternion rotation = RotationFromYawPitch(m_YawRadians, m_PitchRadians);
    m_LastAppliedRotation = rotation;
    const Vector3 forward = rotation.Rotate(Vector3{0.0f, 0.0f, 1.0f});
    const Vector3 right = rotation.Rotate(Vector3{1.0f, 0.0f, 0.0f});
    const Vector3 up{0.0f, 1.0f, 0.0f};

    position = position + forward * (moveZ * kMoveSpeed * dt);
    position = position + right * (moveX * kMoveSpeed * dt);
    position = position + up * (moveY * kVerticalSpeed * dt);

    const Transform nextTransform = Transform::FromTRS(position, rotation, scale);
    world.Query<ECS::Write<Transform>>().Each(
        [&](ECS::EntityHandle entity, Transform& targetTransform)
        {
            if (entity == activeCamera->entity)
                targetTransform = nextTransform;
        });
    world.Query<ECS::Write<WorldTransform>>().Each(
        [&](ECS::EntityHandle entity, WorldTransform& worldTransform)
        {
            if (entity != activeCamera->entity)
                return;
            worldTransform.Position = nextTransform.Position;
            worldTransform.Basis = nextTransform.Basis;
            GameEngine::Components::BumpWorldTransform(world, entity, worldTransform);
        });
}

} // namespace GameEngine::Engine::Renderer
