#pragma once

#include "AssetCore/GUID.h"
#include "ECS/Entity.h"
#include "ECS/Systems.h"
#include "Rendering/Core/Handle.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer
{
class RenderServices;
}

namespace GameEngine::Engine::WorldSystems
{

struct ProceduralGraphStats
{
    bool HasRun = false;
    bool Success = false;
    uint32 InstanceCount = 0u;
    uint32 MeshPartCount = 0u;
    float32 LastEvalMs = 0.0f;
    std::string ResolvedPath;
    std::vector<std::string> Diagnostics;
};

/// Evaluates entities carrying Components::ProceduralGraphRef against live terrain surface
/// properties (height, normal, slope, curvature, splat weights) and non-generated scene
/// footprints (canopy sampling and exclusion zones), spawning unbaked GeneratedEntity meshes.
class ProceduralGraphSystem : public ECS::ISystem
{
  public:
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::EditAndPlay;

    explicit ProceduralGraphSystem(Renderer::RenderServices* renderServices = nullptr);
    ~ProceduralGraphSystem() override;

    const char* GetName() const override { return "ProceduralGraph"; }
    void Update(ECS::World& world, float32 deltaTime) override;

    /// Queues an explicit rebuild for one owner entity on the next update.
    static void RequestRebuild(uint64 worldId, ECS::EntityHandle entity);

    /// Queues an explicit rebuild for every entity referencing `graphGuid` on the next update.
    static void RequestRebuildForGraph(const GUID& graphGuid);

    /// Returns the last recorded evaluation statistics for an owner entity.
    static ProceduralGraphStats GetEntityStats(uint64 worldId, ECS::EntityHandle entity);

  private:
    struct OwnerState
    {
        uint64 Digest = 0u;
        GUID GraphGuid;
        std::vector<ECS::EntityHandle> SpawnedEntities;
        std::vector<Rendering::MeshGPUKey> RegisteredMeshKeys;
    };

    void DestroyOwnerOutputs(ECS::World& world, OwnerState& state);
    void RebuildOwner(ECS::World& world, ECS::EntityHandle owner, const std::string& jsonText,
                      const std::string& resolvedPath, const GUID& graphGuid,
                      uint32 seed, const Mathematics::Vector3& boundsExtent,
                      OwnerState& state);

    Renderer::RenderServices* m_RenderServices = nullptr;
    FlatMap<uint64, OwnerState> m_Owners;
};

} // namespace GameEngine::Engine::WorldSystems
