#pragma once

#include "AssetCore/GUID.h"
#include "Assets/ClusterLOD/MeshletCompression.h"
#include "Engine/Rendering/ClusterLOD/ClusterLODSoftwareRaster.h"
#include "Engine/Rendering/ClusterLOD/ClusterLODVisMaterialShade.h"
#include "Engine/Rendering/IRenderFeature.h"
#include "Mathematics/WorldPosition.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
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

        enum class PoolBufferKind : uint8
        {
            Nodes,
            Clusters,
            Vertices,
            Indices,
            CompressedDesc,
            CompressedWords,
            VertexSkins,
            MorphHeaders,
            MorphDeltas,
        };

        struct BufferPatch
        {
            PoolBufferKind Kind = PoolBufferKind::Nodes;
            uint64 DstByteOffset = 0u;
            uint64 SrcByteOffset = 0u;
            uint64 ByteSize = 0u;
            uint64 Revision = 0u;
        };

        uint64 WorldId = 0;
        uint64 Epoch = 0;
        uint64 PoolEpoch = 0;
        uint64 PoolRevision = 0;
        uint64 GeometryContentKey = 0;
        uint64 MaterialContentKey = 0;
        uint32 MaxDepth = 0u;
        uint32 PageCount = 0u;
        uint32 MaxGroupsPerInstance = 0u;
        uint32 DeformedVertexCount = 0u;
        uint32 DeformedClusterCount = 0u;
        uint32 DeformedNodeCount = 0u;
        std::vector<ClusterLODInstanceGPU> Instances;
        std::vector<Mathematics::WorldPosition> InstanceWorldPositions;
        std::vector<uint32> InstanceMaterialIndices;
        std::vector<ClusterLODVisMaterialGPU> Materials;
        std::vector<ClusterLODNodeGPU> Nodes;
        std::vector<ClusterLODClusterGPU> Clusters;
        std::vector<ClusterLODVertexGPU> Vertices;
        std::vector<ClusterLODVertexSkinGPU> VertexSkins;
        std::vector<ClusterLODMorphHeaderGPU> MorphHeaders;
        std::vector<ClusterLODMorphDeltaGPU> MorphDeltas;
        std::vector<float> MorphWeights;
        std::vector<ClusterLODSkinDispatchGPU> SkinnedDispatches;
        std::vector<uint32> Indices;
        CompressedMeshletStream Compressed;
        std::vector<PageBinding> PageBindings;
        std::vector<BufferPatch> DirtyPatches;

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
    /// Declares an asynchronous GPU->CPU copy of `pageReqBuf` into the readback ring for `worldId`.
    void DeclareGpuPageRequestReadback(Rendering::IDevice& device,
                                       Rendering::RenderGraph::RGFrame& frame,
                                       uint64 worldId,
                                       Rendering::RenderGraph::RGBuffer pageReqBuf,
                                       uint32 pageCount);
    /// Consumes the newest completed page-request readback buffer without stalling.
    void PollGpuPageRequestReadbacks();

    /// Readback snapshot of GPU-side ClusterLOD cull, DAG traversal, and two-phase HZB occlusion counters.
    struct GpuTelemetry
    {
        uint32 SwClusters = 0u;
        uint32 HwClusters = 0u;
        uint32 RetryClusters = 0u;
        uint32 DroppedClusters = 0u;
        uint32 SelectedTriangles = 0u;
        uint32 GpuCandidates = 0u;
        uint32 DagDropped = 0u;
        uint32 HzbTested = 0u;
        uint32 HzbCulled = 0u;
        uint32 HzbRecovered = 0u;
        uint32 VisibleCapacity = 0u;
        bool Clipped = false;
    };

    /// Declares an asynchronous GPU->CPU copy of cull, DAG, and occlusion state into the telemetry readback ring.
    void DeclareGpuTelemetryReadback(Rendering::IDevice& device,
                                     Rendering::RenderGraph::RGFrame& frame,
                                     uint64 worldId,
                                     Rendering::RenderGraph::RGBuffer cullStateBuf,
                                     Rendering::RenderGraph::RGBuffer dagStateBuf,
                                     Rendering::RenderGraph::RGBuffer occlusionStatsBuf);
    /// Consumes the newest completed GPU telemetry readback buffer without stalling and updates DebugMetrics.
    void PollGpuTelemetryReadbacks();
    /// Returns the most recent GPU telemetry snapshot for `worldId` (default-zeroed if none yet).
    GpuTelemetry GetLastGpuTelemetry(uint64 worldId) const;
    /// Records persistent GPU geometry buffer uploads and incremental page patches for diagnostics and tests.
    void RecordGpuGeometryUpload() const;
    uint64 GetGpuGeometryUploadCount() const;
    void RecordGpuPagePatch() const;
    uint64 GetGpuPagePatchCount() const;
    /// Count of fine pages pre-built off-thread on AssetIOService workers and streamed into GPU snapshots.
    uint64 GetDirectStreamedPageCount() const;
    /// Count of fine pages loaded through IDevice::ReadFileToBufferDirectAsync (for example MTLIOCommandQueue).
    uint64 GetDirectGpuIoPageCount() const;
    bool IsFineDomainSupported() const;
    bool IsGpuClusterLodSupported() const;
    void OnFrameSubmittedRG(Rendering::RenderGraph::RGFrame& frame,
                            const Rendering::IDevice::GpuSyncToken& token) override;
    void OnFrameStreamRetiredRG(Rendering::RenderGraph::RGFrame& frame) override;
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
