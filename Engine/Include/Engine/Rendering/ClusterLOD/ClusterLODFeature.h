#pragma once

#include "AssetCore/GUID.h"
#include "Engine/Rendering/ClusterLOD/ClusterLODSoftwareRaster.h"
#include "Engine/Rendering/IRenderFeature.h"
#include "Mathematics/WorldPosition.h"
#include "Types/Types.h"

#include <memory>
#include <span>
#include <vector>

namespace GameEngine
{
class AssetManager;
namespace ECS { class World; }
namespace Engine::Renderer
{

/// Opt-in, raster-only coarse/fine cluster residency. Mutations run before extraction.
/// Preparation, graph declaration and execution share the serialized rendering owner.
class ClusterLODFeature final : public IRenderFeature
{
  public:
    ClusterLODFeature();
    ~ClusterLODFeature() override;

    /// Called during schedule registration, before any geometry declaration.
    bool Initialize(RenderServices& services, AssetManager& assets);
    /// Caller-thread, exclusive ECS preparation; freezes the cut for this app frame.
    void Prepare(ECS::World& world);
    /// Caps the triangles of all cluster LOD instances: groups above the pixel error budget refine
    /// in order of largest projected error until the next one does not fit. 0 (the default) removes
    /// the cap; forced LOD 0 and LOD selection off ignore it. Applies at the next Prepare.
    void SetTriangleBudget(uint64 triangles);

    /// Pause fine geometry and restore the coarse meshes at the next Prepare.
    void SetRuntimeEnabled(bool enabled);

    /// Opt in to GPU-driven DAG traversal + compute software rasterization + GPU page requests.
    /// Does not mutate ECS MeshRenderer handles, so it operates safely even alongside DDGI / probes.
    void SetGpuSoftwareRasterEnabled(bool enabled);
    bool IsGpuSoftwareRasterEnabled() const;

    struct GpuSceneSnapshot
    {
        struct PageBinding
        {
            GUID Model;
            uint32 Unit = 0u;
        };

        uint64 WorldId = 0;
        uint64 Epoch = 0;
        uint32 MaxDepth = 0u;
        uint32 PageCount = 0u;
        uint32 MaxGroupsPerInstance = 0u;
        std::vector<ClusterLODInstanceGPU> Instances;
        std::vector<Mathematics::WorldPosition> InstanceWorldPositions;
        std::vector<ClusterLODNodeGPU> Nodes;
        std::vector<ClusterLODClusterGPU> Clusters;
        std::vector<ClusterLODVertexGPU> Vertices;
        std::vector<uint32> Indices;
        std::vector<PageBinding> PageBindings;

        bool Valid() const
        {
            return !Instances.empty() && !Nodes.empty() && !Clusters.empty() && !Vertices.empty() &&
                   !Indices.empty();
        }
    };

    /// Builds a GPU DAG snapshot of all static ClusterLOD entities in `world` without modifying ECS
    /// handles (safe even when DDGI / reflection probes / planar reflections exist).
    std::shared_ptr<const GpuSceneSnapshot> BuildGpuSceneSnapshot(ECS::World& world) const;
    /// Returns the most recent snapshot cached by Prepare() for `worldId`, or nullptr if none.
    std::shared_ptr<const GpuSceneSnapshot> GetCachedGpuSceneSnapshot(uint64 worldId) const;
    /// Records GPU page request priorities read back from `cluster_lod_dag_traverse` / `cluster_lod_cull`.
    void ApplyGpuPageRequests(uint64 worldId, std::span<const uint32> pagePriorities);
    std::vector<uint32> GetRecordedGpuPageRequests(uint64 worldId) const;
    struct Activity
    {
        bool Available = false;
        bool Enabled = false;
        uint64 SplitInstances = 0;
    };
    /// The last prepared cluster cut for this world.
    Activity ReadActivity(uint64 world) const;
    bool BindWorldGeometry(Rendering::RenderGraph::RGFrame& frame, RenderServices& services,
                           std::weak_ptr<const void> owner) override;
    void OnDeviceRebuilt(Rendering::IDevice* device) override;

  private:
    struct State;
    std::unique_ptr<State> m_State;
};

} // namespace Engine::Renderer
} // namespace GameEngine
