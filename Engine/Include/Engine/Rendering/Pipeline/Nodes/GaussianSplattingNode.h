#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "GaussianSplatting/SplatCloud.h"
#include "GaussianSplatting/SplatLodAndSort.h"

#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

// Per-view 3D Gaussian Splatting render-graph bridge node.
// Maintains active splat clouds, projects and depth-sorts visible Gaussians
// back-to-front per view using GaussianSplatting::SortSplatsBackToFront, and
// stitches cleanly when no splat clouds are active.
class GaussianSplattingNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "GaussianSplatting"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void Declare(RenderPipelineInstance& instance, const PipelineDeclareContext& ctx) override;
    void DeclareForView(ViewDeclare& d) override;

    void SetCloud(GaussianSplatting::SplatCloud cloud) { m_Cloud = std::move(cloud); }
    const GaussianSplatting::SplatCloud& GetCloud() const { return m_Cloud; }
    const std::vector<GaussianSplatting::ProjectedSplat2D>& LastSortedSplats() const { return m_SortedSplats; }

  private:
    std::string m_Id;
    std::string m_OutputKey = "View.Color";
    float m_NearZ = 0.1f;
    GaussianSplatting::SplatCloud m_Cloud;
    std::vector<GaussianSplatting::ProjectedSplat2D> m_SortedSplats;
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
