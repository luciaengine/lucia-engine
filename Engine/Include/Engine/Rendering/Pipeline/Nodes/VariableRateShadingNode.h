#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"

#include <string>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

/// Generates per-tile Variable Rate Shading (R8_UINT) image via VariableRateShadingFeature.
class VariableRateShadingNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "VariableRateShading"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void DeclareForView(ViewDeclare& d) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;

  private:
    std::string m_Id;
    std::string m_PrevColorKey = "HDRSceneColor";
    std::string m_MotionKey = "View.MotionVectors";
    std::string m_OutputKey = "View.VRSRateImage";
    float m_VarianceThreshold = 0.12f;
    float m_MotionThreshold = 4.0f;
    bool m_ForceEnabled = false;
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
