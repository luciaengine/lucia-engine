#pragma once

#include "Engine/Rendering/ClusterLOD/ClusterLODVisMaterialShadeFeature.h"
#include "Engine/Rendering/IRenderFeature.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"

#include <array>
#include <cstdint>
#include <memory>
#include <span>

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

/// Draw record emitted for translucent ClusterLOD clusters rendered in the forward overlay pass.
struct ClusterLODTranslucentDraw
{
    uint32_t InstanceIndex = 0u;
    uint32_t ClusterIndex = 0u;
    uint32_t IndexCount = 0u;
    uint32_t MaterialIndex = 0u;
    float SortDepth = 0.0f;
};

/// End-to-end dual-path (SW micro-cluster + HW macro-cluster) ClusterLOD VisBuffer inputs.
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4324) // ClusterLODVisShadeParamsGPU is 16-byte aligned for GPU upload
#endif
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
    Rendering::RenderGraph::RGBuffer CompressedDescBuffer{};
    uint64_t CompressedDescBytes = 0u;
    Rendering::RenderGraph::RGBuffer CompressedWordsBuffer{};
    uint64_t CompressedWordsBytes = 0u;
    Rendering::RenderGraph::RGBuffer MaterialsBuffer{};
    uint64_t MaterialsBytes = 0u;
    /// Optional upstream GPU cull state carrying `gpuCandidateCount` from DAG traversal.
    Rendering::RenderGraph::RGBuffer CullStateBuffer{};
    /// Optional upstream indirect dispatch args carrying `cullDispatch`.
    Rendering::RenderGraph::RGBuffer IndirectArgsBuffer{};
    Rendering::RenderGraph::RGBuffer LightIndexBuffer{};
    uint64_t LightIndexBytes = 0u;
    Rendering::RenderGraph::RGBuffer ClusterBuffer{};
    uint64_t ClusterBytes = 0u;
    Rendering::RenderGraph::RGBuffer ClusterParamsBuffer{};
    uint64_t ClusterParamsBytes = 0u;
    Rendering::RenderGraph::RGBuffer LightBuffer{};
    uint64_t LightBytes = 0u;
    Rendering::RenderGraph::RGBuffer ViewParamsBuffer{};
    uint64_t ViewParamsBytes = 0u;
    Rendering::RenderGraph::RGTexture VirtualShadowMask{};
    Rendering::RenderGraph::RGTexture IblIrradiance{};
    Rendering::RenderGraph::RGTexture IblPrefilter{};
    Rendering::RenderGraph::RGTexture IblBrdfLut{};
    Rendering::RenderGraph::RGTexture DdgiIrradiance{};
    Rendering::RenderGraph::RGBuffer SpotShadowDataBuffer{};
    Rendering::BufferHandle SpotShadowDataRaw{};
    uint64_t SpotShadowDataOffset = 0u;
    uint64_t SpotShadowDataBytes = 0u;
    Rendering::RenderGraph::RGTexture SpotShadowMap{};
    Rendering::RenderGraph::RGBuffer PointShadowDataBuffer{};
    Rendering::BufferHandle PointShadowDataRaw{};
    uint64_t PointShadowDataOffset = 0u;
    uint64_t PointShadowDataBytes = 0u;
    Rendering::RenderGraph::RGTexture PointShadowMap{};
    Rendering::RenderGraph::RGTexture WrcIrradiance{};
    Rendering::RenderGraph::RGTexture RestirDirect{};
    Rendering::RenderGraph::RGTexture RestirSpecular{};
    Rendering::RenderGraph::RGTexture Phase1HzbTexture{};
    Rendering::RenderGraph::RGTexture HzbTexture{};
    Rendering::DescriptorSetHandle BindlessSet{};
    std::span<const ClusterLODTranslucentDraw> TranslucentDraws{};
    uint32_t CandidateCount = 0u;
    uint32_t VisibleCapacity = 4096u;
    uint32_t MaterialCount = 1u;
    uint32_t Width = 0u;
    uint32_t Height = 0u;
    uint32_t HzbMipCount = 0u;
    bool EnableTwoPassHzbOcclusion = false;
    bool PreferMeshShaders = true;
    bool UseCompressedVertices = false;
    bool HasClusteredLights = false;
    bool HasIblIrradiance = false;
    bool HasIblSpecular = false;
    bool HasDdgiIrradiance = false;
    bool HasLocalShadows = false;
    bool HasWrcGi = false;
    bool HasRestirDirect = false;
    bool HasRestirSpecular = false;
    ClusterLODVisShadeParamsGPU Params{};
};
#ifdef _MSC_VER
#pragma warning(pop)
#endif

/// Deferred PBR color + VisBuffer + CullState outputs produced by ClusterLODVisPipelineFeature.
struct ClusterLODVisPipelineOutputs
{
    Rendering::RenderGraph::RGTexture ShadedColor{};
    Rendering::RenderGraph::RGTexture Depth{};
    Rendering::RenderGraph::RGTexture NormalRoughness{};
    Rendering::RenderGraph::RGBuffer VisBuffer{};
    Rendering::RenderGraph::RGBuffer CullStateBuffer{};
    Rendering::RenderGraph::RGBuffer VisibleBuffer{};
    Rendering::RenderGraph::RGBuffer OcclusionStatsBuffer{};
    bool UsedMeshShaderHwPath = false;
};

/// Reverse-Z depth-tested composite outputs merging ClusterLOD over SceneColor + SceneDepth.
struct ClusterLODVisCompositeOutputs
{
    Rendering::RenderGraph::RGTexture CompositeColor{};
    Rendering::RenderGraph::RGTexture CompositeDepth{};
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

    ClusterLODVisCompositeOutputs DeclareCompositePass(
        Rendering::RenderGraph::RGFrame& frame,
        Rendering::IDevice& device,
        Rendering::RenderGraph::RGTexture sceneColor,
        Rendering::RenderGraph::RGTexture sceneDepth,
        Rendering::RenderGraph::RGTexture clodColor,
        Rendering::RenderGraph::RGTexture clodDepth,
        uint32_t width,
        uint32_t height);

    bool IsReady() const { return m_ShadersReady; }

  private:
    enum Program : size_t
    {
        Cull = 0,
        RasterSw = 1,
        RasterHw = 2,
        MergeHw = 3,
        HzbP2 = 4,
        Composite = 5,
        BuildIndirect = 6,
        ProgramCount = 7,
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
    bool m_TranslucentPipelineReady = false;
    std::array<ComputeProgram, ProgramCount> m_Programs{};
    Rendering::GraphicsPipelineId m_MeshPipeline{};
    Rendering::DescriptorSetLayoutDesc m_MeshSet0Layout{};
    Rendering::GraphicsPipelineId m_TranslucentPipeline{};
    Rendering::DescriptorSetLayoutDesc m_TranslucentSet0Layout{};
    Rendering::BufferHandle m_FallbackCompDesc{};
    Rendering::BufferHandle m_FallbackCompWords{};
    Rendering::SamplerHandle m_PointSampler{};
    ClusterLODVisMaterialShadeFeature m_MaterialShade;
};

} // namespace GameEngine::Engine::Renderer
