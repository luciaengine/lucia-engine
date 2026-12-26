#pragma once

#include <cstdint>
#include <type_traits>

namespace GameEngine::Components
{

enum class FluidPhysicsMode : std::uint8_t
{
    Sph = 0,
    Flip = 1,
    Soil = 2,
    Rod = 3,
};

struct FluidPhysics
{
    FluidPhysicsMode Mode = FluidPhysicsMode::Sph;

    // SPH liquid solver parameters
    float SphSmoothingRadius = 0.2f;
    float SphRestDensity = 1000.0f;
    float SphPressureStiffness = 3.0f;
    float SphViscosity = 0.18f;
    float SphSurfaceTension = 0.0728f;

    // FLIP/PIC MAC-grid solver parameters
    float FlipRatio = 0.9f;
    float FlipOverRelaxation = 1.7f;
    float FlipGravityY = -9.81f;

    // Granular soil deposition parameters
    float SoilAngleOfReposeDeg = 35.0f;
    float SoilVoxelSize = 0.25f;
    std::int32_t SoilSourceX = 10;
    std::int32_t SoilSourceZ = 10;

    // Stiff rod chain solver parameters
    float RodGravityY = -9.81f;
    float RodLinearDamping = 0.02f;
    float RodAngularDamping = 0.04f;
};

static_assert(std::is_trivially_copyable_v<FluidPhysics>,
              "FluidPhysics must remain trivially copyable for ECS");
static_assert(sizeof(FluidPhysics) <= 512,
              "FluidPhysics must stay <= 512 bytes so ECS chunks stay compact");

} // namespace GameEngine::Components
