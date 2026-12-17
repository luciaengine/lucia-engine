#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"

#include <string>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

/// World Hash-Grid Radiance Cache + Screen Probes GI node delegating to WorldRadianceCacheFeature.
class WorldRadianceCacheNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "WorldRadianceCache"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void DeclareForView(ViewDeclare& d) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;

  private:
    std::string m_Id;
    std::string m_DepthKey;
    std::string m_WorldPosKey = "View.WorldPosDepth";
    std::string m_WorldNormalKey = "View.WorldNormalRoughness";
    std::string m_AlbedoMetallicKey = "View.AlbedoMetallic";
    std::string m_DirectLightKey = "DirectLight";
    std::string m_SceneColorKey = "HDRSceneColor";
    std::string m_HzbKey = "View.HZB";
    std::string m_OutputKey = "IndirectGI";
    float m_BaseCellSize = 0.25f;
    uint32_t m_RaysPerProbe = 64u;
    bool m_EnableScreenSpaceTrace = true;
    bool m_ForceEnabled = false;
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
