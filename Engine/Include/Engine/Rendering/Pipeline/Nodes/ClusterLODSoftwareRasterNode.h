#pragma once

#include "Engine/Rendering/ClusterLOD/ClusterLODSoftwareRaster.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Types/FlatMap.h"

#include <array>
#include <memory>
#include <string>

namespace GameEngine::Rendering
{
class IDevice;
} // namespace GameEngine::Rendering

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

/// Per-view RenderGraph node wiring GPU ClusterLOD DAG traversal, two-phase frustum/HZB
/// SW/HW culling, SW compute rasterization, and visibility attribute resolve
/// (`ClusterLODDepth`, `ClusterLODNormalUv`) for worlds using `ClusterLODFeature`.
class ClusterLODSoftwareRasterNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "ClusterLODSoftwareRaster"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void DeclareForView(ViewDeclare& d) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;

  private:
    struct WorldPoolState
    {
        std::array<std::string, 13> StaticBufferNames{};
        std::array<uint64, 9> AllocatedBytes{};
        std::array<uint64, 3> DeformedAllocatedBytes{};
        uint64 DeformedStaticSyncedKey = 0u;
        uint64 LastAppliedPoolEpoch = 0u;
        uint64 LastAppliedPoolRevision = 0u;
        uint64 LastAppliedGeomKey = 0u;
    };

    bool EnsureRasterizer(Rendering::IDevice& device);

    std::string m_Id;
    std::string m_HzbRef = Names::View::HZB;
    std::string m_DepthOutRef = "ClusterLODDepth";
    std::string m_NormalUvOutRef = "ClusterLODNormalUv";
    std::string m_ViewOutRef = "ClusterLODView";
    std::string m_InstancesOutRef = "ClusterLODInstances";
    std::string m_ClustersOutRef = "ClusterLODClusters";
    std::string m_CandidatesOutRef = "ClusterLODCandidates";
    std::string m_VerticesOutRef = "ClusterLODVertices";
    std::string m_IndicesOutRef = "ClusterLODIndices";
    std::string m_CompressedDescOutRef = "ClusterLODCompressedDesc";
    std::string m_CompressedWordsOutRef = "ClusterLODCompressedWords";
    std::string m_MaterialsOutRef = "ClusterLODMaterials";
    std::string m_CullStateOutRef = "ClusterLODCullState";
    std::string m_DagStateOutRef = "ClusterLODDagState";
    std::string m_VisibleOutRef = "ClusterLODVisible";
    std::string m_IndirectArgsOutRef = "ClusterLODIndirectArgs";
    float m_ErrorThresholdPx = 1.5f;
    float m_SwMaxDiameterPx = kClusterLODSoftwareMaxDiameterPx;

    Rendering::IDevice* m_Device = nullptr;
    FlatMap<uint64, std::unique_ptr<WorldPoolState>> m_WorldPoolStates;
    FlatMap<uint64, ClusterLODCameraCutState> m_ViewCutStates;
    ClusterLODSoftwareRasterizer m_Rasterizer;
    bool m_Attempted = false;
    bool m_Ready = false;
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
