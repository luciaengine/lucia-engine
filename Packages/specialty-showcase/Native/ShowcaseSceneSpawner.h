#pragma once

#include <cstddef>

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine::SpecialtyShowcase
{

// Spawns one live entity per currently registered BlueprintBin showcase component,
// arranged evenly on a circle of `radiusMeters` around the origin in the XZ plane.
// Resolves components strictly via ECS::ComponentRegistry and ECS::ComponentFactory
// with no cross-package header coupling, skipping any unregistered components.
std::size_t SpawnLiveShowcaseRing(ECS::World& world, float radiusMeters = 10.0f);

} // namespace GameEngine::SpecialtyShowcase
