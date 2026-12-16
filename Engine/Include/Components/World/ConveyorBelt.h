#pragma once

#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <type_traits>

namespace GameEngine::Components
{

/// Oriented conveyor belt surface transporting overlapping bodies and entities along DirectionLocal.
struct ConveyorBelt
{
    Mathematics::Vector3 DirectionLocal{0.0f, 0.0f, 1.0f};
    float32 SpeedMps = 2.0f;
    Mathematics::Vector3 HalfExtents{1.0f, 0.5f, 4.0f};
    bool Active = true;
};

static_assert(std::is_trivially_copyable_v<ConveyorBelt>, "ConveyorBelt must be trivially copyable for ECS");
static_assert(std::is_standard_layout_v<ConveyorBelt>, "ConveyorBelt must be standard layout for ECS");

} // namespace GameEngine::Components
