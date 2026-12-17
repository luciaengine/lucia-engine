#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"

#include <string>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

/// Shared SVGF/ReBLUR spatiotemporal denoiser node delegating to SpatiotemporalDenoiserFeature.
class SpatiotemporalDenoiserNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "SpatiotemporalDenoiser"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void DeclareForView(ViewDeclare& d) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;

  private:
    std::string m_Id;
    std::string m_InputKey = "NoisyRadiance";
    std::string m_DepthKey;
    std::string m_WorldPosKey = "View.WorldPosDepth";
    std::string m_NormalRoughnessKey = "View.WorldNormalRoughness";
    std::string m_MotionKey = "View.MotionVectors";
    std::string m_OutputKey = "DenoisedRadiance";
    uint32_t m_AtrousIterations = 3u;
    bool m_ForceEnabled = false;
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
