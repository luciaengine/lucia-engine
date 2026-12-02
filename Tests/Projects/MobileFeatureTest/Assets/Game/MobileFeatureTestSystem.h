#pragma once

#include <GameSDK/System.h>

namespace MobileFeatureTest
{
struct MobileFeatureTestSystem : ECS::SystemBase
{
    void OnUpdate(ECS::World& world, float deltaTime);

  private:
    bool m_PostEffectsEnabled = true;
    bool m_GamepadWasDown = false;
};
} // namespace MobileFeatureTest
