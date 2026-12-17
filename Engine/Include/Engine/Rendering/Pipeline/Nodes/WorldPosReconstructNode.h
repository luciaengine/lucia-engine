#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"

#include <string>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

/// Render-pipeline node that reconstructs world-space G-buffer textures when next-gen passes are active.
class WorldPosReconstructNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "WorldPosReconstruct"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;
    void DeclareForView(ViewDeclare& d) override;

  private:
    std::string m_Id;
    std::string m_DepthKey = "View.DepthResolved";
    std::string m_SceneColorKey = "SceneColorOIT";
    std::string m_WorldPosOutKey = "View.WorldPosDepth";
    std::string m_NormalOutKey = "View.WorldNormalRoughness";
    std::string m_AlbedoOutKey = "View.AlbedoMetallic";
    bool m_ForceEnabled = false;
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
