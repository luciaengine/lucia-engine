#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "GaussianSplatting/SplatCloud.h"
#include "GaussianSplatting/SplatLodAndSort.h"
#include "GaussianSplatting/SplatRegionEditor.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Materials/Shader/ShaderMeta.h"
#include "Types/FlatMap.h"

#include <memory>
#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer
{
struct GaussianSplatSubmission;
}

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

// Project and sort Gaussian splats per view. The graph shares uploads and modifier results across views.
class GaussianSplattingNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "GaussianSplatting"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void Declare(RenderPipelineInstance& instance, const PipelineDeclareContext& ctx) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;
    void DeclareForView(ViewDeclare& d) override;

    void SetCloud(GaussianSplatting::SplatCloud cloud);
    const GaussianSplatting::SplatCloud& GetCloud() const { return m_Cloud; }
    const std::vector<GaussianSplatting::ProjectedSplat2D>& LastSortedSplats() const { return m_SortedSplats; }
    bool HasGpuPipelines() const
    {
        return m_ProjectShader.Pipeline.IsValid() && m_PrepareIndirectShader.Pipeline.IsValid() &&
               m_RadixHistShader.Pipeline.IsValid() && m_RadixScanBlocksShader.Pipeline.IsValid() &&
               m_RadixScanShader.Pipeline.IsValid() && m_RadixScanApplyShader.Pipeline.IsValid() &&
               m_RadixScatterShader.Pipeline.IsValid() && m_RenderPipeline.IsValid();
    }

  private:
    struct CachedComputeShader
    {
        std::unique_ptr<Rendering::ShaderMeta> Meta;
        Rendering::ComputePipelineId Pipeline{};
        Rendering::DescriptorSetDesc Set0{};
        bool LoadAttempted = false;
    };

    struct FrameCloud
    {
        RenderGraph::RGBuffer Splats{};
        RenderGraph::RGBuffer ShRest{};
        uint32_t SplatCount = 0;
        uint32_t ShDegree = 0;
    };

    void EnsureResources(Rendering::IDevice* device);
    bool LoadComputeShaderPkg(Rendering::IDevice* device, const std::string& path,
                              const char* debugName, CachedComputeShader& outShader);
    CachedComputeShader* ResolveCustomComputeShader(Rendering::IDevice* device, const std::string& path);

    static FrameCloud PrepareStaticCloud(RenderGraph::RGFrame& frame, const std::string& name,
                                         const GaussianSplatting::SplatCloud& cloud,
                                         const GaussianSplatting::SplatRegionTable* regions,
                                         uint32_t shDegree, uint64_t key, const char* uploadPass);
    FrameCloud PrepareWorldSubmission(Rendering::IDevice* device, RenderGraph::RGFrame& frame,
                                      RenderServices& services, uint64_t worldId,
                                      const GaussianSplatSubmission& sub);

    std::string m_Id;
    std::string m_OutputKey = "View.Color";
    float m_NearZ = 0.1f;
    GaussianSplatting::SplatCloud m_Cloud;
    uint64_t m_LocalCloudRevision = 1u;
    std::vector<GaussianSplatting::ProjectedSplat2D> m_SortedSplats;

    bool m_LoadAttempted = false;
    CachedComputeShader m_ProjectShader{};
    CachedComputeShader m_PrepareIndirectShader{};
    CachedComputeShader m_RadixHistShader{};
    CachedComputeShader m_RadixScanBlocksShader{};
    CachedComputeShader m_RadixScanShader{};
    CachedComputeShader m_RadixScanApplyShader{};
    CachedComputeShader m_RadixScatterShader{};
    Rendering::GraphicsPipelineId m_RenderPipeline{};
    RenderGraph::RGBuffer m_DummyStorage{};
    RenderGraph::RGFrameStamp m_CloudFrame;
    FrameCloud m_LocalFrameCloud;
    FlatMap<uint64_t, std::vector<FrameCloud>> m_WorldFrameClouds;
    Rendering::DescriptorSetDesc m_RenderSet0{.debugName = "GaussianSplat.Render.Set0", .transient = true};

    FlatMap<std::string, CachedComputeShader> m_CustomComputeShaders;
    float m_ElapsedTimeSeconds = 0.0f;
    float m_LastDeltaTimeSeconds = 0.0f;
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
