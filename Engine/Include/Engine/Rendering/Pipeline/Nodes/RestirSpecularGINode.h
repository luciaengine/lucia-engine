#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"

#include <string>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

/// 1-spp GGX VNDF ReSTIR Specular / Glossy GI node delegating to RestirSpecularGIFeature.
class RestirSpecularGINode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "RestirSpecularGI"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void DeclareForView(ViewDeclare& d) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;

  private:
    std::string m_Id;
    std::string m_DepthKey;
    std::string m_WorldPosKey = "View.WorldPosDepth";
    std::string m_NormalRoughnessKey = "View.WorldNormalRoughness";
    std::string m_AlbedoMetallicKey = "View.AlbedoMetallic";
    std::string m_SceneColorKey = "HDRSceneColor";
    std::string m_MotionKey = "View.MotionVectors";
    std::string m_OutputKey = "SpecularGI";
    float m_RoughnessCutoff = 0.85f;
    uint32_t m_SpatialNeighbors = 4u;
    bool m_ForceEnabled = false;
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
