#pragma once

#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <type_traits>

namespace GameEngine::Components
{

/// Moving watercraft hull wake source injecting Kelvin/transverse water ripples via VesselWakeSystem.
struct VesselWake
{
    Mathematics::Vector3 Velocity{0.0f, 0.0f, 0.0f};
    float32 BeamMeters = 2.0f;
    float32 DraftMeters = 0.6f;
    float32 ImpulseStrength = 0.12f;
    bool Active = true;
};

static_assert(std::is_trivially_copyable_v<VesselWake>, "VesselWake must be trivially copyable for ECS");
static_assert(std::is_standard_layout_v<VesselWake>, "VesselWake must be standard layout for ECS");

} // namespace GameEngine::Components
