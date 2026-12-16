#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"

#include <string>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

// Per-view diegetic world-space UI quad compositor node.
// Renders submitted UIRenderSpace::WorldSpace panels into the HDR scene color target
// with Reverse-Z depth occlusion against scene geometry.
class WorldSpaceUINode final : public IRenderPipelineNode
{
  public:
    ~WorldSpaceUINode() override;

    const char* GetTypeName() const override { return "WorldSpaceUI"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void Declare(RenderPipelineInstance& instance, const PipelineDeclareContext& ctx) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;
    void DeclareForView(ViewDeclare& d) override;

    bool HasGpuPipeline() const { return m_Pipeline.IsValid(); }

  private:
    void EnsureResources(Rendering::IDevice* device);

    std::string m_Id;
    std::string m_OutputKey = "View.Color";
    bool m_Enabled = true;
    bool m_LoadAttempted = false;
    Rendering::IDevice* m_Device = nullptr;
    Rendering::GraphicsPipelineId m_Pipeline{};
    Rendering::DescriptorSetDesc m_Set0{.debugName = "WorldSpaceUI.Set0", .transient = true};
    Rendering::SamplerHandle m_LinearSampler{};
    Rendering::SamplerHandle m_PointSampler{};
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
