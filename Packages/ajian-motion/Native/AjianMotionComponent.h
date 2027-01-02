#pragma once

#include <cstdint>
#include <type_traits>

namespace GameEngine::Components
{

enum class AjianGaitModeId : std::uint8_t
{
    Idle = 0,
    Walk = 1,
    Run = 2,
    Sprint = 3,
    Wave = 4,
    Reach = 5,
    Turn = 6,
};

struct AjianMotion
{
    bool Enabled = true;
    bool Playing = true;
    bool UseClipPlayback = false;
    AjianGaitModeId Mode = AjianGaitModeId::Walk;

    float StrideLength = 0.72f;
    float CadenceHz = 1.65f;
    float StepHeight = 0.14f;
    float ArmSwing = 0.65f;
    float HipBounce = 0.04f;
    float HipSway = 0.03f;
    float TorsoLeanDegrees = 6.0f;
    float GestureWeight = 0.0f;
    float GestureSpeed = 1.25f;
    float TurnRateDegreesPerSec = 45.0f;
    float PlaybackSpeed = 1.0f;
    float ExportFps = 30.0f;
};

static_assert(std::is_trivially_copyable_v<AjianMotion>,
              "AjianMotion must remain trivially copyable for ECS");
static_assert(sizeof(AjianMotion) <= 256,
              "AjianMotion must stay compact (<= 256 bytes) for ECS chunks");

} // namespace GameEngine::Components
