#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"

#include <string>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

/// Render-pipeline node that runs optical frame interpolation when enabled in NextGenRenderOptions.
class FrameInterpolationNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "FrameInterpolation"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;
    void DeclareForView(ViewDeclare& d) override;

  private:
    std::string m_Id;
    std::string m_InputKey = "LDRAfterLensDistortion";
    std::string m_OutputKey = "LDRAfterFrameInterpolation";
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
