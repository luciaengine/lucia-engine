#pragma once

#include "AssetCore/GUID.h"
#include "Components/Transform.h"
#include "ECS/ECS.h"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/ShadowCasterChanges.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Vector4.h"
#include "Types/FlatMap.h"

#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine
{
struct Mesh;
namespace Components
{
struct WorldTransform;
}
} // namespace GameEngine

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine::Engine::Renderer
{
class RenderServices;

/// CPU mesh & material description submitted by procedural geometry plugins.
struct ProceduralMeshPayload
{
    std::shared_ptr<const Mesh> CpuMesh;
    Mathematics::BoundingBox LocalBounds{};
    uint64_t GeometryRevision = 0u;
    Mathematics::Vector4 BaseColor{0.72f, 0.72f, 0.72f, 1.0f};
    float Roughness = 0.65f;
    float Metallic = 0.0f;
    bool DoubleSided = false;
    bool IsTreeOrFoliage = false;
    bool CastsShadows = true;
    /// Per-instance log2 coverage bias consumed by GPU LOD selection and small-feature size culling (negative culls/coarsens sooner).
    float LodBias = 0.0f;
    /// Bitmask of render layers this procedural mesh belongs to (defaults to Default layer 0 = 1u).
    uint32_t RenderLayerMaskBits = 1u;
    /// Optional explicit material GUID. When null, ProceduralMeshInstanceService creates and caches
    /// a default StandardPBR material keyed by (providerId, BaseColor, Roughness, Metallic, DoubleSided).
    GUID MaterialOverrideGuid{};
};

/// Per-instance world transform and optional RGBA tint submitted via UpsertEntityInstances.
struct ProceduralInstanceTransform
{
    Components::WorldTransform Transform{};
    Mathematics::Vector4 Custom0{1.0f, 1.0f, 1.0f, 1.0f};
};

/// Shared GPU upload, GPUScene instance submission, pick handle, and CPU mesh cache for procedural
/// geometry packages. Safe to call with `renderServices == nullptr` (or `GetGPUScene() == nullptr`)
/// in headless/test worlds: the CPU mesh, bounds, and revision remain cached for external queries.
class ProceduralMeshInstanceService
{
public:
    static ProceduralMeshInstanceService& Get();

    /// Uploads (only when GeometryRevision changes) and submits the entity's procedural mesh to
    /// GPUScene and active views. Passing `renderServices == nullptr` caches only the CPU mesh.
    void UpsertEntityMesh(std::string_view providerId,
                          RenderServices* renderServices,
                          ECS::World& world,
                          ECS::EntityHandle entity,
                          const Components::WorldTransform& worldTransform,
                          const ProceduralMeshPayload& payload,
                          std::vector<ShadowCasterChangeSphere>* changedCasters = nullptr);

    /// Uploads one shared prototype mesh (only when GeometryRevision changes) and submits all
    /// `instances` to GPUScene and matching views for hardware-instanced rendering and culling.
    void UpsertEntityInstances(std::string_view providerId,
                               RenderServices* renderServices,
                               ECS::World& world,
                               ECS::EntityHandle entity,
                               const ProceduralMeshPayload& payload,
                               std::span<const ProceduralInstanceTransform> instances);

    /// Releases cached GPU mesh, GPUScene instance, and CPU mesh for one entity.
    void ReleaseEntity(std::string_view providerId,
                       uint64_t worldId,
                       ECS::EntityHandle entity,
                       RenderServices* renderServices = nullptr);

    /// Releases all entities (and cached GPU resources) owned by a provider.
    void ReleaseProvider(std::string_view providerId, RenderServices* renderServices = nullptr);

    /// Returns true if any procedural provider currently owns an entry for `entity` in `worldId`.
    bool HasEntity(uint64_t worldId, ECS::EntityHandle entity) const;

    /// Returns the entity-level material override GUID assigned via drag-and-drop (null if unset).
    GUID GetEntityMaterialOverride(uint64_t worldId, ECS::EntityHandle entity) const;

    /// Sets (or clears when null) an entity-level material override for all procedural entries owned
    /// by `entity` in `worldId`. Immediately updates live GPUScene instances when `renderServices`
    /// is provided and the target material is registered. Returns true if the entity exists.
    bool SetEntityMaterialOverride(uint64_t worldId,
                                   ECS::EntityHandle entity,
                                   const GUID& materialGuid,
                                   RenderServices* renderServices = nullptr);

    /// Resolves cached CPU mesh metadata for ExternalProceduralProviders.
    bool ResolveExternalMesh(std::string_view providerId,
                             ECS::World& world,
                             ECS::EntityHandle entity,
                             ExternalProceduralMeshInfo& outInfo) const;

    /// Returns the registered MeshGPUHandle raw id (0 if headless or not yet uploaded).
    uint64_t GetMeshGpuHandleId(std::string_view providerId,
                                uint64_t worldId,
                                ECS::EntityHandle entity) const;

    /// Returns the cached GeometryRevision for an entity (0 if not present).
    uint64_t GetGeometryRevision(std::string_view providerId,
                                 uint64_t worldId,
                                 ECS::EntityHandle entity) const;

    /// Appends live GPUScene instances owned by `providerId` in `world` for Surface Blending.
    void CollectSurfaceBlendInstances(std::string_view providerId,
                                      ECS::World& world,
                                      std::vector<ExternalSurfaceBlendInstance>& outInstances) const;

    /// Computes an axis-aligned BoundingBox from a Mesh's vertex positions.
    static Mathematics::BoundingBox ComputeBoundingBox(const Mesh& mesh);

    /// Computes area-weighted smooth vertex normals from triangle indices (leaving degenerate verts +Y).
    static void RecomputeSmoothNormals(Mesh& mesh);

private:
    struct EntityKey
    {
        std::string ProviderId;
        uint64_t WorldId = 0u;
        uint64_t EntityBits = 0u;

        bool operator==(const EntityKey& other) const noexcept
        {
            return WorldId == other.WorldId &&
                   EntityBits == other.EntityBits &&
                   ProviderId == other.ProviderId;
        }

        bool operator<(const EntityKey& other) const noexcept
        {
            if (WorldId != other.WorldId)
                return WorldId < other.WorldId;
            if (EntityBits != other.EntityBits)
                return EntityBits < other.EntityBits;
            return ProviderId < other.ProviderId;
        }
    };

    struct WorldEntityKey
    {
        uint64_t WorldId = 0u;
        uint64_t EntityBits = 0u;

        bool operator==(const WorldEntityKey& other) const noexcept
        {
            return WorldId == other.WorldId && EntityBits == other.EntityBits;
        }

        bool operator<(const WorldEntityKey& other) const noexcept
        {
            if (WorldId != other.WorldId)
                return WorldId < other.WorldId;
            return EntityBits < other.EntityBits;
        }
    };

    struct Entry
    {
        std::shared_ptr<const Mesh> CpuMesh;
        Mathematics::BoundingBox LocalBounds{};
        GUID MeshGuid{};
        GUID DefaultMaterialGuid{};
        GUID MaterialGuid{};
        uint64_t GeometryRevision = 0u;
        uint64_t MeshGpuHandleId = 0u;
        uint32_t GpuInstanceIndex = 0xFFFFFFFFu;
        std::vector<uint32_t> GpuInstanceIndices;
        uint64_t DeviceGeneration = 0u;
        float WorldBoundingRadiusMeters = 0.5f;
        bool IsTreeOrFoliage = false;
    };

    static GUID EnsureDefaultMaterial(std::string_view providerId,
                                      RenderServices& renderServices,
                                      const ProceduralMeshPayload& payload);

    static void ReleaseGpuEntry(Entry& entry, RenderServices* renderServices);

    mutable std::mutex m_Mutex;
    FlatMap<EntityKey, Entry> m_Entries;
    FlatMap<WorldEntityKey, GUID> m_EntityMaterialOverrides;
};

} // namespace GameEngine::Engine::Renderer
