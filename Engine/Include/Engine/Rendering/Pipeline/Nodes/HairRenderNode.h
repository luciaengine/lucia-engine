#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"

#include <string>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

/// Strand-based groom pipeline node running XPBD simulation and Marschner shading when active grooms exist.
class HairRenderNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "HairRender"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void DeclareForView(ViewDeclare& d) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;

  private:
    bool m_DeepOpacity = false;
    std::string m_Id;
    std::string m_InputKey = "SceneColor";
    std::string m_DepthKey = "View.DepthResolved";
    std::string m_OutputKey = "SceneColorHair";
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
