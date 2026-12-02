#include "Game/MobileFeatureTestSystem.h"

#include "Components/Name.h"
#include "Components/Rendering/PostProcessVolume.h"
#include "Core/Engine.h"
#include "Input/InputScriptApi.h"
#include "Input/InputSystem.h"

#include <algorithm>
#include <chrono>

namespace MobileFeatureTest
{
void MobileFeatureTestSystem::OnUpdate(ECS::World& world, float)
{
    using namespace GameEngine;

    auto* input = EngineCore::GetInstance().GetRuntimeInput();
    if (!input)
        return;

    const bool gamepadDown = input->IsGamepadButtonDown(0, Input::GamepadButton::A);
    const bool gamepadPressed = gamepadDown && !m_GamepadWasDown;
    m_GamepadWasDown = gamepadDown;
    const bool touchPressed = std::ranges::any_of(input->GetTouchEvents(), [](const Platform::TouchEvent& event)
    {
        return event.Phase == Platform::TouchPhase::Began;
    });
    if (!touchPressed && !gamepadPressed && !input->WasKeyPressed(static_cast<int>(Input::Key::Space)))
        return;

    m_PostEffectsEnabled = !m_PostEffectsEnabled;
    world.Query<ECS::Read<Components::Name>, ECS::Write<Components::PostProcessVolume>>().Each(
        [this](const Components::Name& name, Components::PostProcessVolume& volume)
        {
            if (name.View() == "Device Test Post FX")
                volume.Weight = m_PostEffectsEnabled ? 1.0f : 0.0f;
        });

    const Input::RumbleEffect enabledPulse{0.6f, 0.28f, std::chrono::milliseconds(110)};
    const Input::RumbleEffect disabledPulse{0.25f, 0.1f, std::chrono::milliseconds(65)};
    input->Rumble(m_PostEffectsEnabled ? enabledPulse : disabledPulse);
}
} // namespace MobileFeatureTest
