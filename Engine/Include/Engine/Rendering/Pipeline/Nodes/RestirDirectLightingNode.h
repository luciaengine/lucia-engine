#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"

#include <string>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

/// Spatiotemporal ReSTIR Direct Illumination node delegating to RestirDirectLightingFeature.
class RestirDirectLightingNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "RestirDirectLighting"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void DeclareForView(ViewDeclare& d) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;

  private:
    std::string m_Id;
    std::string m_PassthroughKey;
    std::string m_DepthKey;
    std::string m_WorldPosKey = "View.WorldPosDepth";
    std::string m_NormalRoughnessKey = "View.WorldNormalRoughness";
    std::string m_AlbedoMetallicKey = "View.AlbedoMetallic";
    std::string m_ShadowMaskKey = "View.ShadowVisibilityMask";
    std::string m_LightBufferKey = "LightBuffer";
    std::string m_OutputKey = "ReSTIRDirectLight";
    uint32_t m_CandidateCount = 32u;
    bool m_EnableDenoise = true;
    bool m_ForceEnabled = false;
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
