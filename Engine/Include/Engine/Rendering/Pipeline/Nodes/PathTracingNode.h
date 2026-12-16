#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Engine/Rendering/Pipeline/ViewMotionVectors.h"

#include <string>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

// Per-view native hardware ray-traced path tracing node driven by PathTracingEffect
// and RenderServices::GetPathTracingService(). Zero-cost passthrough when disabled.
class PathTracingNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "PathTracing"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void Declare(RenderPipelineInstance& instance, const PipelineDeclareContext& ctx) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;
    void DeclareForView(ViewDeclare& d) override;

  private:
    std::string m_Id;
    std::string m_InputKey = "HDRSSSR";
    std::string m_OutputKey = "HDRPathTrace";
    ViewMotionVectors m_MotionVectors;
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
