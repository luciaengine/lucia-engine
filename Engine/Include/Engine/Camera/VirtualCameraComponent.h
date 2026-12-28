#pragma once

#include <cstdint>
#include <type_traits>

namespace GameEngine::Components
{

/// Mode selector for the ECS virtual camera rig component.
enum class VirtualCameraMode : uint8_t
{
    ThirdPerson = 0,
    Follow2D = 1,
    Framing = 2,
};

/// Trivially copyable POD component configuring a virtual camera rig driven by VirtualCameraSystem.
struct VirtualCameraRig
{
    VirtualCameraMode Mode = VirtualCameraMode::ThirdPerson;
    uint64_t FollowTargetBits = 0u;
    float ArmLength = 4.5f;
    float HeightOffset = 1.6f;
    float PitchDeg = 0.0f;
    float YawDeg = 0.0f;
    float ShakeTrauma = 0.0f;
    float Damping = 10.0f;
    bool Active = true;
};

static_assert(std::is_trivially_copyable_v<VirtualCameraRig>);
static_assert(std::is_standard_layout_v<VirtualCameraRig>);

} // namespace GameEngine::Components
