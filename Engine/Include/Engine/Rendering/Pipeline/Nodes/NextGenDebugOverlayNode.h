#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"

#include <string>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

/// Viewport debug visualizer node rendering VRS, ReSTIR confidence, GI cells, reactive mask, or ClusterLOD IDs.
class NextGenDebugOverlayNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "NextGenDebugOverlay"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void DeclareForView(ViewDeclare& d) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;

  private:
    std::string m_Id;
    std::string m_InputKey = "HDRLocalExposure";
    std::string m_OutputKey = "HDRLocalExposure";
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
