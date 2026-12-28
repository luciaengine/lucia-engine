#pragma once

#include "Engine/Rendering/RenderSceneDeltaAbi.h"
#include "Types/FlatMap.h"
#include "Types/FlatSet.h"

#include <cstdint>
#include <vector>

namespace GameEngine::ECS
{
class World;
} // namespace GameEngine::ECS

namespace GameEngine::Engine::Renderer
{

/// Incremental, deterministic C-ABI scene delta stream extractor for foreign-device backends.
/// Emits only created/changed component records and removed entity IDs on steady frames.
class RenderSceneDeltaExtractor
{
  public:
    RenderSceneDeltaExtractor() = default;

    void ForceFullSync();
    GeRenderSceneDeltaPacket Extract(ECS::World& world, uint64_t frameIndex);

    static uint64_t ComputeDigest(const GeRenderSceneDeltaPacket& packet);

  private:
    bool m_ForceFullSync = true;
    FlatMap<uint64_t, uint64_t> m_TransformHashes;
    FlatMap<uint64_t, uint64_t> m_MeshHashes;
    FlatMap<uint64_t, uint64_t> m_SpriteHashes;
    FlatMap<uint64_t, uint64_t> m_LightHashes;
    FlatMap<uint64_t, uint64_t> m_CameraHashes;
    FlatSet<uint64_t> m_LastEntities;

    std::vector<GeRenderTransformDelta> m_Transforms;
    std::vector<GeRenderMeshInstanceDelta> m_MeshInstances;
    std::vector<GeRenderSpriteDelta> m_Sprites;
    std::vector<GeRenderLightDelta> m_Lights;
    std::vector<GeRenderCameraDelta> m_Cameras;
    std::vector<uint64_t> m_RemovedEntities;
};

} // namespace GameEngine::Engine::Renderer
