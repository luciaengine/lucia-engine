#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"

#include <string>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

/// Applies OBB-projected deferred/VisBuffer decals onto HDR scene color.
class VisBufferDecalNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "VisBufferDecal"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void DeclareForView(ViewDeclare& d) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;

  private:
    std::string m_Id;
    std::string m_InputKey = "HDRSSSR";
    std::string m_DepthKey = "View.DepthResolved";
    std::string m_WorldPosKey = "View.WorldPosDepth";
    std::string m_NormalRoughnessKey = "View.WorldNormalRoughness";
    std::string m_OutputKey = "HDRVisDecal";
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
