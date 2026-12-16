#pragma once

#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <type_traits>

namespace GameEngine::Components
{

/// Momentum-theory rotor downwash emitter driving aerodynamic cloth/particle wash via DownwashUpdateSystem.
struct RotorDownwash
{
    Mathematics::Vector3 ThrustAxis{0.0f, -1.0f, 0.0f};
    float32 RotorRadiusMeters = 4.0f;
    float32 InducedVelocityMps = 18.0f;
    float32 GroundY = 0.0f;
    float32 MaxRangeMeters = 25.0f;
    bool EmitDustMedia = false;
    bool Active = true;
};

static_assert(std::is_trivially_copyable_v<RotorDownwash>, "RotorDownwash must be trivially copyable for ECS");
static_assert(std::is_standard_layout_v<RotorDownwash>, "RotorDownwash must be standard layout for ECS");

} // namespace GameEngine::Components
