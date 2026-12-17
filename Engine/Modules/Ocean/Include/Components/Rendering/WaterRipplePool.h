#pragma once

#include "Mathematics/Vector2.h"
#include "Types/Types.h"

namespace GameEngine::Components
{

// Marks a bounded shallow-water pool, pond, fountain, or puddle simulated by WaterRippleSimulation.
// Centered on WorldTransform.Position; Y sets the water surface elevation.
struct WaterRipplePool
{
    // @ge-tooltip Half-width (X) and half-length (Z) of the simulated ripple pool in local meters.
    Mathematics::Vector2 HalfExtents{4.0f, 4.0f};
    // @ge-tooltip Grid resolution along both X and Z axes (N x N heightfield texels).
    uint32 Resolution = 128u;           // @ge-range 16 512
    // @ge-tooltip Wave propagation speed in meters per second.
    float32 WaveSpeed = 1.6f;           // @ge-range 0.1 10
    // @ge-tooltip Exponential wave energy damping per second.
    float32 Damping = 1.4f;             // @ge-range 0.05 10
    // @ge-tooltip Maximum vertical wave displacement amplitude in meters.
    float32 MaxAmplitude = 0.25f;       // @ge-range 0.01 2
    // @ge-tooltip Multiplier applied when encoding height gradients into surface normals.
    float32 NormalStrength = 2.0f;      // @ge-range 0.1 10
    // @ge-tooltip Vertical distance above/below WaterY within which splashers disturb the pool.
    float32 InteractionHeightBand = 1.0f; // @ge-range 0.05 10
    // @ge-tooltip Default splash radius (m) for automatically tracked physics bodies and characters.
    float32 AutoSplashRadius = 0.35f;   // @ge-range 0.05 5
    // @ge-tooltip Default splash impulse strength for automatically tracked physics bodies and characters.
    float32 AutoSplashStrength = 0.08f; // @ge-range -1 1
    // @ge-tooltip Minimum movement distance (m) before an auto-tracked body injects another ripple impulse.
    float32 AutoSplashMinMove = 0.04f;  // @ge-range 0.001 1
    // @ge-tooltip Raindrop impulses per second at full rain intensity.
    float32 RainDropRate = 8.0f;        // @ge-range 0 120
    // @ge-tooltip Peak displacement strength of each weather raindrop splash.
    float32 RainSplashStrength = 0.035f; // @ge-range 0 1
    // @ge-tooltip Footprint radius (m) of each weather raindrop splash.
    float32 RainSplashRadius = 0.16f;   // @ge-range 0.02 2
    // @ge-tooltip Draw a standalone shallow-water quad for this pool; disable when perturbing a LakeSurface or puddle.
    bool RenderStandaloneSurface = true;
    // @ge-tooltip Automatically inject splashes from moving non-static PhysicsBody and CharacterController entities.
    bool AutoSplashPhysicsBodies = true;
    // @ge-tooltip Inject stochastic raindrop ripples when active weather has rain/hail (respecting overhead shelters).
    bool ReactToRain = true;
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
