#pragma once

#include <cstdint>
#include <type_traits>

namespace GameEngine::Components
{

enum class NekoAnimatorStatePreset : std::uint8_t
{
    Idle = 0,
    Alert = 1,
    Wave = 2,
    Crouch = 3,
};

struct NekoAnimator
{
    bool Enabled = true;
    bool Playing = true;
    bool Looping = true;
    NekoAnimatorStatePreset StatePreset = NekoAnimatorStatePreset::Idle;

    float TimelineSpeed = 1.0f;
    float FrameRate = 30.0f;
    float CrossFadeDuration = 0.25f;

    float BreathingAmplitudeDegrees = 2.4f;
    float BreathingFrequencyHz = 0.30f;
    float HeadYawDegrees = 0.0f;
    float HeadPitchDegrees = 0.0f;
    float SpineLeanDegrees = 0.0f;

    bool PinLeftFoot = true;
    bool PinRightFoot = true;
    bool PinLeftHand = false;
    bool PinRightHand = false;
    float PinBlendRate = 12.0f;

    float LeftHandOffset[3] = {0.0f, 0.0f, 0.0f};
    float RightHandOffset[3] = {0.0f, 0.0f, 0.0f};
    float LeftFootOffset[3] = {0.0f, 0.0f, 0.0f};
    float RightFootOffset[3] = {0.0f, 0.0f, 0.0f};

    float ScrubTimeSeconds = 0.0f;
    std::uint32_t ScrubSerial = 0u;
    std::int32_t StepFramesDelta = 0;
    std::uint32_t StepSerial = 0u;
    std::uint32_t AddKeyframeSerial = 0u;
    std::uint32_t DeleteKeyframeSerial = 0u;
};

static_assert(std::is_trivially_copyable_v<NekoAnimator>,
              "NekoAnimator must remain trivially copyable for ECS");
static_assert(sizeof(NekoAnimator) <= 256,
              "NekoAnimator must stay compact (<= 256 bytes) for ECS chunks");

} // namespace GameEngine::Components
