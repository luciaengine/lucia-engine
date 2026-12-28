#pragma once

#include "Engine/Rendering/ClusterLOD/ClusterLODVisMaterialShade.h"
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

/// Inputs for ClusterLOD visibility-buffer tile classification and deferred PBR shading.
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4324) // ClusterLODVisShadeParamsGPU is 16-byte aligned for GPU upload
#endif
struct ClusterLODVisShadeInputs
{
    Rendering::RenderGraph::RGBuffer ViewBuffer{};
    uint64_t ViewBufferBytes = sizeof(ClusterLODCullViewGPU);
    Rendering::RenderGraph::RGBuffer InstancesBuffer{};
    uint64_t InstancesBytes = 0u;
    Rendering::RenderGraph::RGBuffer ClustersBuffer{};
    uint64_t ClustersBytes = 0u;
    Rendering::RenderGraph::RGBuffer VerticesBuffer{};
    uint64_t VerticesBytes = 0u;
    Rendering::RenderGraph::RGBuffer IndicesBuffer{};
    uint64_t IndicesBytes = 0u;
    Rendering::RenderGraph::RGBuffer CompressedDescBuffer{};
    uint64_t CompressedDescBytes = 0u;
    Rendering::RenderGraph::RGBuffer CompressedWordsBuffer{};
    uint64_t CompressedWordsBytes = 0u;
    Rendering::RenderGraph::RGBuffer VisibleBuffer{};
    uint64_t VisibleBytes = 0u;
    Rendering::RenderGraph::RGBuffer VisBuffer{};
    uint64_t VisBufferBytes = 0u;
    Rendering::RenderGraph::RGBuffer MaterialsBuffer{};
    uint64_t MaterialsBytes = 0u;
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
    Rendering::DescriptorSetHandle BindlessSet{};
    uint32_t Width = 0u;
    uint32_t Height = 0u;
    uint32_t MaterialCount = 1u;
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

/// Deferred PBR outputs + indirect dispatch buffer emitted by ClusterLODVisMaterialShadeFeature.
struct ClusterLODVisShadeOutputs
{
    Rendering::RenderGraph::RGTexture ShadedColor{};
    Rendering::RenderGraph::RGTexture Depth{};
    Rendering::RenderGraph::RGTexture NormalRoughness{};
    Rendering::RenderGraph::RGBuffer IndirectArgs{};
};

/// Tile-classified indirect deferred PBR material shader over ClusterLOD VisBuffer.
class ClusterLODVisMaterialShadeFeature : public IRenderFeature
{
  public:
    ClusterLODVisMaterialShadeFeature();
    ~ClusterLODVisMaterialShadeFeature() override;

    void OnDeviceRebuilt(Rendering::IDevice* device) override;
    void RequestPipelinesAhead(Rendering::IDevice& device);

    /// Declares ClearArgs -> VisClassify -> DispatchIndirect(VisShade).
    ClusterLODVisShadeOutputs DeclarePasses(
        Rendering::RenderGraph::RGFrame& frame,
        Rendering::IDevice& device,
        const ClusterLODVisShadeInputs& inputs,
        const ClusterLODVisShadeSettings& settings);

    bool IsReady() const { return m_ShadersReady; }

  private:
    enum Program : size_t
    {
        Classify = 0,
        Shade = 1,
        ShadeBindless = 2,
        ProgramCount = 3,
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
    bool m_BindlessShadeReady = false;
    std::array<ComputeProgram, ProgramCount> m_Programs{};
    Rendering::SamplerHandle m_PointSampler{};
    Rendering::SamplerHandle m_LinearSampler{};
    Rendering::TextureHandle m_FallbackCube{};
};

} // namespace GameEngine::Engine::Renderer
