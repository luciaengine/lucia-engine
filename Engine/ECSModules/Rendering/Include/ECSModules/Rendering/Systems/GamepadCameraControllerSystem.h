#pragma once

#include "ECS/Systems.h"
#include "Input/InputSystem.h"
#include "Mathematics/Quaternion.h"

#include <functional>
#include <utility>

namespace GameEngine::Engine::Renderer
{

// Default first-person fly camera in Play Mode and standalone Player when a game has no scripts yet.
// Supports gamepad navigation, mouse FPS look (click-to-lock or RMB hold), and WASD/Arrow/Q/E/Space/Shift movement.
// Runs before TransformHierarchy so local camera motion reaches WorldTransform the same frame.
class GamepadCameraControllerSystem : public ECS::ISystem
{
public:
    using HasGameScriptsFn = std::function<bool(ECS::World&)>;

    // The fly camera moves while the game is paused.
    static constexpr ECS::SystemTime Time = ECS::SystemTime::Real;
    // Runs only in Play (and standalone Player); in Edit mode a controller navigates the Scene View.
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::PlayOnly;

    explicit GamepadCameraControllerSystem(Input::InputSystem* inputSystem = nullptr,
                                           HasGameScriptsFn hasGameScripts = {})
        : m_InputSystem(inputSystem)
        , m_HasGameScripts(std::move(hasGameScripts))
    {
    }

    const char* GetName() const override { return "GamepadCameraController"; }

    void Update(ECS::World& world, float32 deltaTime) override;

private:
    void ResetState();
    void ReleasePointerLockIfOwned(Input::InputSystem* input);

    Input::InputSystem* m_InputSystem = nullptr;
    HasGameScriptsFn m_HasGameScripts;
    int m_ActivePadIndex = 0;
    bool m_RequestedPointerLock = false;
    float m_SmoothedMoveX = 0.0f;
    float m_SmoothedMoveY = 0.0f;
    float m_SmoothedMoveZ = 0.0f;
    float m_YawRadians = 0.0f;
    float m_PitchRadians = 0.0f;
    Mathematics::Quaternion m_LastAppliedRotation{};
    ECS::EntityHandle m_LastCameraEntity{};
    bool m_OrientationInitialized = false;
};

} // namespace GameEngine::Engine::Renderer
