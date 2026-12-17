#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"

#include <string>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

/// Cross-platform Temporal Super-Resolution + RCAS node delegating to TemporalSuperResolutionFeature.
class TemporalSuperResolutionNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "TemporalSuperResolution"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void DeclareForView(ViewDeclare& d) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;

  private:
    std::string m_Id;
    std::string m_InputKey = "HDRSceneColor";
    std::string m_DepthKey = "View.DepthResolved";
    std::string m_MotionKey = "View.MotionVectors";
    std::string m_ReactiveKey = "ReactiveMask";
    std::string m_OutputKey = "UpscaledColor";
    bool m_EnableRcas = true;
    float m_Sharpness = 0.35f;
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
