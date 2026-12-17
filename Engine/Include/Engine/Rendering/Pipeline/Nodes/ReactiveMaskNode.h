#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"

#include <string>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

/// Render-pipeline node that generates an automatic R8_UNORM temporal reactive mask.
class ReactiveMaskNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "ReactiveMask"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;
    void DeclareForView(ViewDeclare& d) override;

  private:
    std::string m_Id;
    std::string m_CurrentColorKey = "HDRFogGlow";
    std::string m_OpaqueColorKey = "SceneColor";
    std::string m_MotionKey = "View.MotionVectors";
    std::string m_DepthKey = "View.DepthResolved";
    std::string m_OutputKey = "View.ReactiveMask";
    bool m_ForceEnabled = false;
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
