#pragma once

#include "Mathematics/WorldPosition.h"
#include "TerrainECS/GrassInteractionVolumeGPU.h"
#include "Types/Types.h"

#include <memory>
#include <vector>

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine::TerrainECS
{

/// Per-tick GPU snapshot of the vegetation interaction capsules derived from characters, moving
/// physics bodies with simple collider shapes, and wheeled vehicles, plus under-damped spring-back
/// wake trails and landing impact shockwaves. Coordinates are offsets from `bladeFrameOrigin`,
/// the frame of the consumer's positions.
class GrassInteractionVolumeExtractor
{
public:
    GrassInteractionVolumeExtractor();
    ~GrassInteractionVolumeExtractor();

    GrassInteractionVolumeExtractor(const GrassInteractionVolumeExtractor&) = delete;
    GrassInteractionVolumeExtractor& operator=(const GrassInteractionVolumeExtractor&) = delete;
    GrassInteractionVolumeExtractor(GrassInteractionVolumeExtractor&&) noexcept;
    GrassInteractionVolumeExtractor& operator=(GrassInteractionVolumeExtractor&&) noexcept;

    /// When `deltaTimeSeconds > 0`, advances per-world wake springs, computes finite-difference
    /// velocities for bodies without a live physics handle velocity, detects landing impacts, and
    /// emits wake trails and release spring-backs after active pushers. When `deltaTimeSeconds <= 0`,
    /// performs stateless active-pusher extraction.
    const std::vector<GrassInteractionVolumeGPU>& Extract(ECS::World& world,
                                                          const Mathematics::WorldPosition& bladeFrameOrigin,
                                                          float32 deltaTimeSeconds = 0.0f);

    void Reset();

private:
    struct State;
    std::unique_ptr<State> m_State;
    std::vector<GrassInteractionVolumeGPU> m_Volumes;
};

} // namespace GameEngine::TerrainECS
