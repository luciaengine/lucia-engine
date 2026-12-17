#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"

#include <string>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

/// Unified froxel volumetric lighting + aerial perspective node delegating to VolumetricFroxelLightingFeature.
class VolumetricFroxelLightingNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "VolumetricFroxelLighting"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void DeclareForView(ViewDeclare& d) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;

  private:
    std::string m_Id;
    std::string m_InputKey = "HDRSubsurface";
    std::string m_DepthKey = "View.DepthResolved";
    std::string m_OutputKey = "HDRVolumetricFroxel";
    bool m_Force = false;
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
