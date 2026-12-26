#pragma once

#include "AssetCore/GUID.h"
#include "ECS/ECS.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine
{
struct Mesh;
}

namespace GameEngine::Engine::Renderer
{

/// CPU geometry descriptor exposed by procedural rendering plugins (without creating a
/// circular dependency from Engine or Editor onto any plugin module).
struct ExternalProceduralMeshInfo
{
    std::shared_ptr<const Mesh> CpuMesh;
    GUID MeshGuid{};
    uint64_t GeometryRevision = 0u;
    bool IsTreeOrFoliage = false;
    float LocalBoundingRadiusMeters = 0.5f;
};

using ExternalCpuMeshResolver = std::function<bool(ECS::World&, ECS::EntityHandle, ExternalProceduralMeshInfo&)>;

/// Registers or replaces a named provider that exposes CPU mesh geometry for procedural entities.
void RegisterExternalCpuMeshProvider(std::string_view providerId, ExternalCpuMeshResolver resolver);

/// Removes a previously registered CPU mesh provider.
void UnregisterExternalCpuMeshProvider(std::string_view providerId);

/// Resolves CPU mesh metadata for a procedural entity across all registered providers.
bool ResolveExternalCpuMesh(ECS::World& world, ECS::EntityHandle entity, ExternalProceduralMeshInfo& outInfo);

/// GPU instance descriptor exposed by procedural rendering plugins so screen-space Surface Blending
/// and its diagnostic views cover non-MeshRenderer procedural instances.
struct ExternalSurfaceBlendInstance
{
    ECS::EntityHandle Entity{};
    uint32_t GpuInstanceIndex = 0xFFFFFFFFu;
    bool IsTreeOrFoliage = false;
    float WorldBoundingRadiusMeters = 0.5f;
};

using ExternalSurfaceBlendInstanceCollector =
    std::function<void(ECS::World&, std::vector<ExternalSurfaceBlendInstance>&)>;

/// Registers or replaces a named provider that enumerates GPU instances for Surface Blending.
void RegisterExternalSurfaceBlendInstanceProvider(std::string_view providerId,
                                                  ExternalSurfaceBlendInstanceCollector collector);

/// Removes a previously registered Surface Blend GPU instance provider.
void UnregisterExternalSurfaceBlendInstanceProvider(std::string_view providerId);

/// Collects all registered procedural GPU instances in `world`.
void CollectExternalSurfaceBlendInstances(ECS::World& world, std::vector<ExternalSurfaceBlendInstance>& outInstances);

} // namespace GameEngine::Engine::Renderer
