#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Engine/Rendering/Pipeline/ViewMotionVectors.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Materials/Shader/ShaderMeta.h"

#include <memory>
#include <string>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

// Per-pixel camera and object motion blur compute pass driven by MotionBlurEffect
// and Lucia's shared ViewMotionVectors + camera history.
class MotionBlurNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "MotionBlur"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void Declare(RenderPipelineInstance& instance, const PipelineDeclareContext& ctx) override;
    void DeclareForView(ViewDeclare& d) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;

  private:
    void LoadShader(GameEngine::Rendering::IDevice* device);

    std::string m_Id;
    std::string m_InputKey = "HDRPhysicalDoF";
    std::string m_DepthKey = "View.DepthResolved";
    std::string m_OutputKey = "HDRMotionBlur";
    bool m_LoadAttempted = false;
    bool m_WarnedBindingMismatch = false;
    GameEngine::Rendering::ComputePipelineId m_Pipeline{};
    std::unique_ptr<GameEngine::Rendering::ShaderMeta> m_Meta;
    GameEngine::Rendering::DescriptorSetLayoutDesc m_Set0Layout{};
    GameEngine::Rendering::SamplerHandle m_LinearSampler{};
    GameEngine::Rendering::SamplerHandle m_PointSampler{};
    ViewMotionVectors m_MotionVectors{};
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
