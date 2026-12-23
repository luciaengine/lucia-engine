#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "GaussianSplatting/SplatCloud.h"
#include "GaussianSplatting/SplatLodAndSort.h"
#include "GaussianSplatting/SplatRegionEditor.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"

#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

// Per-view 3D Gaussian Splatting render-graph bridge node.
// Maintains active splat clouds, projects and depth-sorts visible Gaussians
// back-to-front per view using GaussianSplatting::SortSplatsBackToFront, and
// executes GPU EWA projection + premultiplied instanced splat drawing when active.
class GaussianSplattingNode final : public IRenderPipelineNode
{
  public:
    ~GaussianSplattingNode() override;
    const char* GetTypeName() const override { return "GaussianSplatting"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void Declare(RenderPipelineInstance& instance, const PipelineDeclareContext& ctx) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;
    void DeclareForView(ViewDeclare& d) override;

    void SetCloud(GaussianSplatting::SplatCloud cloud) { m_Cloud = std::move(cloud); }
    const GaussianSplatting::SplatCloud& GetCloud() const { return m_Cloud; }
    const std::vector<GaussianSplatting::ProjectedSplat2D>& LastSortedSplats() const { return m_SortedSplats; }
    bool HasGpuPipelines() const
    {
        return m_ProjectPipeline.IsValid() && m_RadixHistPipeline.IsValid() &&
               m_RadixScanPipeline.IsValid() && m_RadixScatterPipeline.IsValid() &&
               m_RenderPipeline.IsValid();
    }

  private:
    void EnsureResources(Rendering::IDevice* device);

    std::string m_Id;
    std::string m_OutputKey = "View.Color";
    float m_NearZ = 0.1f;
    GaussianSplatting::SplatCloud m_Cloud;
    std::vector<GaussianSplatting::ProjectedSplat2D> m_SortedSplats;

    bool m_LoadAttempted = false;
    Rendering::IDevice* m_Device = nullptr;
    Rendering::ComputePipelineId m_ProjectPipeline{};
    Rendering::ComputePipelineId m_RadixHistPipeline{};
    Rendering::ComputePipelineId m_RadixScanPipeline{};
    Rendering::ComputePipelineId m_RadixScatterPipeline{};
    Rendering::GraphicsPipelineId m_RenderPipeline{};
    Rendering::SamplerHandle m_PointSampler{};
    Rendering::DescriptorSetDesc m_ProjectSet0{.debugName = "GaussianSplat.Project.Set0", .transient = true};
    Rendering::DescriptorSetDesc m_RadixHistSet0{.debugName = "GaussianSplat.RadixHist.Set0", .transient = true};
    Rendering::DescriptorSetDesc m_RadixScanSet0{.debugName = "GaussianSplat.RadixScan.Set0", .transient = true};
    Rendering::DescriptorSetDesc m_RadixScatterSet0{.debugName = "GaussianSplat.RadixScatter.Set0", .transient = true};
    Rendering::DescriptorSetDesc m_RenderSet0{.debugName = "GaussianSplat.Render.Set0", .transient = true};
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
