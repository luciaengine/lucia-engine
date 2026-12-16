#pragma once

// The WaterRipples script API: allows gameplay scripts to inject shallow-water splashes into active
// WaterRipplePool volumes and query displaced water surface height at world positions. Every marked
// declaration is generated into the C# class WaterRipples; native scripts call the same functions.

#include "Mathematics/WorldPosition.h"

namespace GameEngine::ECS
{
class World;
} // namespace GameEngine::ECS

namespace GameEngine::Ocean::Script
{

/// Injects a circular splash impulse at `position` into any active WaterRipplePool whose horizontal
/// bounds and vertical interaction height band cover the point. Returns true if a pool was perturbed.
// @ge-script @ge-context @ge-engine-thread
bool InjectSplash(ECS::World& world, Mathematics::WorldPosition position, float radiusMeters, float strength);

/// Samples the combined shallow-water ripple height displacement in meters at `position` across any
/// matching WaterRipplePool in `world`. Returns 0 outside active pools.
// @ge-script @ge-context @ge-engine-thread
float SampleHeight(ECS::World& world, Mathematics::WorldPosition position);

/// Returns true when `world` has at least one active simulated WaterRipplePool.
// @ge-script @ge-context @ge-engine-thread
bool HasPools(ECS::World& world);

} // namespace GameEngine::Ocean::Script
