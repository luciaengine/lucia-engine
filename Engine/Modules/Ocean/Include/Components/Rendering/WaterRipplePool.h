#pragma once

#include "Mathematics/Vector2.h"
#include "Types/Types.h"

namespace GameEngine::Components
{

// Marks a bounded shallow-water pool, pond, fountain, or puddle simulated by WaterRippleSimulation.
// Centered on WorldTransform.Position; Y sets the water surface elevation.
struct WaterRipplePool
{
    Mathematics::Vector2 HalfExtents{4.0f, 4.0f};
    uint32 Resolution = 128u;           // @ge-range 16 512
    float32 WaveSpeed = 1.6f;           // @ge-range 0.1 10
    float32 Damping = 1.4f;             // @ge-range 0.05 10
    float32 MaxAmplitude = 0.25f;       // @ge-range 0.01 2
    float32 NormalStrength = 2.0f;      // @ge-range 0.1 10
    float32 InteractionHeightBand = 1.0f; // @ge-range 0.05 10
};

// Marks an entity (character feet, floating object, wading prop) that injects wakes/splashes
// into any WaterRipplePool it moves through.
struct WaterRippleSplasher
{
    float32 SplashRadius = 0.35f;       // @ge-range 0.05 5
    float32 SplashStrength = 0.08f;     // @ge-range -1 1
    float32 MinMoveDistance = 0.02f;    // @ge-range 0.001 1
};

} // namespace GameEngine::Components
