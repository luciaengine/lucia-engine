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

// Per-view 3D Gaussian Splatting render-graph bridge node.
// Maintains persistent device-local GPU splat buffers (both static .ply/.sog clouds and
// GPU-generated procedural clouds), executes stackable GPU Splat Shader Modifiers once per
// frame, performs per-view EWA projection + frustum compaction + hierarchical 2-level GPU
// radix sort + DrawIndirect premultiplied ellipse rasterization.
class GaussianSplattingNode final : public IRenderPipelineNode
{
  public:
    ~GaussianSplattingNode() override;
    const char* GetTypeName() const override { return "GaussianSplatting"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void Declare(RenderPipelineInstance& instance, const PipelineDeclareContext& ctx) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;
    void DeclareForView(ViewDeclare& d) override;

    void SetCloud(GaussianSplatting::SplatCloud cloud)
    {
        m_Cloud = std::move(cloud);
        ++m_LocalCloudRevision;
    }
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

    struct CachedGpuCloud
    {
        Rendering::BufferHandle BaseSplatsBuf{};
        Rendering::BufferHandle AttributesBuf{};
        Rendering::BufferHandle ShRestBuf{};
        Rendering::BufferHandle ActiveSplatsBuf{};
        Rendering::BufferHandle PingPongSplatsBuf{};
        uint32_t SplatCount = 0u;
        uint32_t ShDegree = 0u;
        bool Procedural = false;
        bool HasActiveModifiers = false;
        uint64_t SourceFingerprint = 0u;
        uint64_t LastUsedFrame = 0u;
        uint64_t PreparedFrame = 0u;
    };

    struct RetiredBuffer
    {
        uint64_t RetireFrame = 0u;
        Rendering::BufferHandle Handle{};
    };

    void EnsureResources(Rendering::IDevice* device);
    bool LoadComputeShaderPkg(Rendering::IDevice* device, const std::string& path,
                              const char* debugName, CachedComputeShader& outShader);
    CachedComputeShader* ResolveCustomComputeShader(Rendering::IDevice* device, const std::string& path);

    void RetireBuffer(Rendering::BufferHandle& handle);
    void RetireCloudBuffers(CachedGpuCloud& entry);
    void FlushRetiredBuffers(bool forceAll);
    void EvictStaleClouds();

    CachedGpuCloud* PrepareWorldSubmission(Rendering::IDevice* device,
                                           Rendering::RenderGraph::RGFrame& frame,
                                           RenderServices& services,
                                           uint64_t worldId,
                                           const GaussianSplatSubmission& sub);
    CachedGpuCloud* PrepareLocalCloud(Rendering::IDevice* device,
                                      Rendering::RenderGraph::RGFrame& frame);

    std::string m_Id;
    std::string m_OutputKey = "View.Color";
    float m_NearZ = 0.1f;
    GaussianSplatting::SplatCloud m_Cloud;
    uint64_t m_LocalCloudRevision = 1u;
    std::vector<GaussianSplatting::ProjectedSplat2D> m_SortedSplats;

    bool m_LoadAttempted = false;
    Rendering::IDevice* m_Device = nullptr;
    CachedComputeShader m_ProjectShader{};
    CachedComputeShader m_PrepareIndirectShader{};
    CachedComputeShader m_RadixHistShader{};
    CachedComputeShader m_RadixScanBlocksShader{};
    CachedComputeShader m_RadixScanShader{};
    CachedComputeShader m_RadixScanApplyShader{};
    CachedComputeShader m_RadixScatterShader{};
    Rendering::GraphicsPipelineId m_RenderPipeline{};
    Rendering::SamplerHandle m_PointSampler{};
    Rendering::BufferHandle m_DummyStorageBuf{};
    bool m_DummyStorageCleared = false;
    Rendering::DescriptorSetDesc m_RenderSet0{.debugName = "GaussianSplat.Render.Set0", .transient = true};

    FlatMap<std::string, CachedComputeShader> m_CustomComputeShaders;
    FlatMap<uint64_t, CachedGpuCloud> m_GpuClouds;
    std::vector<RetiredBuffer> m_RetiredBuffers;

    uint64_t m_FrameCounter = 1u;
    float m_ElapsedTimeSeconds = 0.0f;
    float m_LastDeltaTimeSeconds = 0.0f;
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
