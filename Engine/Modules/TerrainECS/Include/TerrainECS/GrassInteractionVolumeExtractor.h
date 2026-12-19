#pragma once

#include "Mathematics/WorldPosition.h"
#include "TerrainECS/GrassInteractionVolumeGPU.h"
#include "Types/Types.h"

#include <vector>

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine::TerrainECS
{

/// Per-tick GPU snapshot of the grass interaction capsules derived from characters, moving physics
/// bodies with simple collider shapes, and wheeled vehicles. Coordinates are offsets from
/// `bladeFrameOrigin`, the frame of the blade positions the grass wind pass reads.
class GrassInteractionVolumeExtractor
{
public:
    const std::vector<GrassInteractionVolumeGPU>& Extract(ECS::World& world,
                                                          const Mathematics::WorldPosition& bladeFrameOrigin);

private:
    std::vector<GrassInteractionVolumeGPU> m_Volumes;
};

} // namespace GameEngine::TerrainECS
