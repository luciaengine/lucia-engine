#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"

#include <string>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

/// Screen-space arbitrary mesh-to-mesh and mesh-to-terrain blending RenderGraph node.
/// Runs post-opaque (after World, ClusterLOD, and DecalProjector) and pre-translucency /
/// pre-fog / pre-bloom / pre-upscale.
class SurfaceBlendNode final : public IRenderPipelineNode
{
public:
    const char* GetTypeName() const override { return "SurfaceBlend"; }
    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;
    void DeclareForView(ViewDeclare& d) override;

private:
    std::string m_Id;
    std::string m_InputKey = "SceneColor";
    std::string m_DepthKey = "View.DepthResolved";
    std::string m_SurfaceIdKey = "View.SurfaceBlendId.Written";
    std::string m_OutputKey = "SceneColor";
    bool m_ForceEnabled = false;
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
