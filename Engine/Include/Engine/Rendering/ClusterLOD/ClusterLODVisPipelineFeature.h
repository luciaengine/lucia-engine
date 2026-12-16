#pragma once

#include "Engine/Rendering/ClusterLOD/ClusterLODVisMaterialShadeFeature.h"
#include "Engine/Rendering/IRenderFeature.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"

#include <array>
#include <cstdint>
#include <memory>

namespace GameEngine::Rendering
{
struct ShaderMeta;
}

namespace GameEngine::Engine::Renderer
{

/// Atomic stats counters written by cluster_lod_vis_hzb_p2.comp.
struct alignas(16) ClusterLODOcclusionStatsGPU
{
    uint32_t Tested = 0u;
    uint32_t Culled = 0u;
    uint32_t Recovered = 0u;
    uint32_t Pad0 = 0u;
};
static_assert(sizeof(ClusterLODOcclusionStatsGPU) == 16u, "ClusterLODOcclusionStatsGPU must match std430");

/// End-to-end dual-path (SW micro-cluster + HW macro-cluster) ClusterLOD VisBuffer inputs.
struct ClusterLODVisPipelineInputs
{
    Rendering::RenderGraph::RGBuffer ViewBuffer{};
    uint64_t ViewBufferBytes = sizeof(ClusterLODCullViewGPU);
    Rendering::RenderGraph::RGBuffer InstancesBuffer{};
    uint64_t InstancesBytes = 0u;
    Rendering::RenderGraph::RGBuffer ClustersBuffer{};
    uint64_t ClustersBytes = 0u;
    Rendering::RenderGraph::RGBuffer CandidatesBuffer{};
    uint64_t CandidatesBytes = 0u;
    Rendering::RenderGraph::RGBuffer VerticesBuffer{};
    uint64_t VerticesBytes = 0u;
    Rendering::RenderGraph::RGBuffer IndicesBuffer{};
    uint64_t IndicesBytes = 0u;
    Rendering::RenderGraph::RGBuffer MaterialsBuffer{};
    uint64_t MaterialsBytes = 0u;
    /// Optional upstream GPU cull state carrying `gpuCandidateCount` from DAG traversal.
    Rendering::RenderGraph::RGBuffer CullStateBuffer{};
    Rendering::RenderGraph::RGTexture VirtualShadowMask{};
    Rendering::RenderGraph::RGTexture Phase1HzbTexture{};
    Rendering::RenderGraph::RGTexture HzbTexture{};
    Rendering::DescriptorSetHandle BindlessSet{};
    uint32_t CandidateCount = 0u;
    uint32_t VisibleCapacity = 4096u;
    uint32_t MaterialCount = 1u;
    uint32_t Width = 0u;
    uint32_t Height = 0u;
    uint32_t HzbMipCount = 0u;
    bool EnableTwoPassHzbOcclusion = false;
    bool PreferMeshShaders = true;
    ClusterLODVisShadeParamsGPU Params{};
};

/// Deferred PBR color + VisBuffer + CullState outputs produced by ClusterLODVisPipelineFeature.
struct ClusterLODVisPipelineOutputs
{
    Rendering::RenderGraph::RGTexture ShadedColor{};
    Rendering::RenderGraph::RGBuffer VisBuffer{};
    Rendering::RenderGraph::RGBuffer CullStateBuffer{};
    Rendering::RenderGraph::RGBuffer VisibleBuffer{};
    Rendering::RenderGraph::RGBuffer OcclusionStatsBuffer{};
    bool UsedMeshShaderHwPath = false;
};

/// Unified GPU ClusterLOD Cull -> SW + HW VisBuffer Raster -> Tile Classify -> Deferred PBR Shade feature.
class ClusterLODVisPipelineFeature : public IRenderFeature
{
  public:
    ClusterLODVisPipelineFeature();
    ~ClusterLODVisPipelineFeature() override;

    void OnDeviceRebuilt(Rendering::IDevice* device) override;
    void RequestPipelinesAhead(Rendering::IDevice& device);

    ClusterLODVisPipelineOutputs DeclarePasses(
        Rendering::RenderGraph::RGFrame& frame,
        Rendering::IDevice& device,
        const ClusterLODVisPipelineInputs& inputs,
        const ClusterLODVisShadeSettings& shadeSettings = {});

    bool IsReady() const { return m_ShadersReady; }

  private:
    enum Program : size_t
    {
        Cull = 0,
        RasterSw = 1,
        RasterHw = 2,
        MergeHw = 3,
        HzbP2 = 4,
        ProgramCount = 5,
    };

    struct ComputeProgram
    {
        Rendering::ComputePipelineId Pipeline{};
        std::unique_ptr<Rendering::ShaderMeta> Meta;
        Rendering::DescriptorSetLayoutDesc Set0Layout{};
    };

    bool EnsureResources(Rendering::IDevice& device);
    void ResetCachedResources();

    Rendering::IDevice* m_Device = nullptr;
    bool m_LoadAttempted = false;
    bool m_ShadersReady = false;
    bool m_MeshPipelineReady = false;
    std::array<ComputeProgram, ProgramCount> m_Programs{};
    Rendering::GraphicsPipelineId m_MeshPipeline{};
    Rendering::DescriptorSetLayoutDesc m_MeshSet0Layout{};
    Rendering::SamplerHandle m_PointSampler{};
    ClusterLODVisMaterialShadeFeature m_MaterialShade;
};

} // namespace GameEngine::Engine::Renderer
