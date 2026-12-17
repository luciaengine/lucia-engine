#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"

#include <string>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

/// Adaptive Voxel-Based Order-Independent Transparency node delegating to AdaptiveVoxelOitFeature.
class AdaptiveVoxelOitNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "AdaptiveVoxelOit"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void DeclareForView(ViewDeclare& d) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;

  private:
    std::string m_Id;
    std::string m_InputKey = "HDRSceneColor";
    std::string m_DepthKey = "View.DepthResolved";
    std::string m_FragmentBufferKey = "AvboitFragments";
    std::string m_OutputKey = "HDROit";
    uint32_t m_VoxelSlices = 16u;
    bool m_ForceEnabled = false;
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
