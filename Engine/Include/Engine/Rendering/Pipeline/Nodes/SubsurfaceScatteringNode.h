#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Engine/Rendering/SubsurfaceScattering.h"

#include <string>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

/// Screen-Space Subsurface Scattering pipeline node delegating to SubsurfaceScatteringFeature.
class SubsurfaceScatteringNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "SubsurfaceScattering"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void DeclareForView(ViewDeclare& d) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;

  private:
    std::string m_Id;
    std::string m_InputKey = "HDRSceneColor";
    std::string m_DepthKey = "View.DepthResolved";
    std::string m_MaskKey;
    std::string m_OutputKey = "HDRSubsurface";
    bool m_ForceEnabled = false;
    bool m_UseProfileTable = false;
    bool m_HasProfileOverride = false;
    SubsurfaceProfileId m_ProfileId = SubsurfaceProfileId::HumanSkin;
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
