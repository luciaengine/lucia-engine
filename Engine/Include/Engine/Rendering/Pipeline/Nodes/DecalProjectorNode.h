#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Rendering/Core/Device.h"

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
class DecalProjectorNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "DecalProjector"; }
    bool Initialize(std::string, std::string, std::string*) override { return true; }
    void DeclareForView(ViewDeclare& view) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;

  private:
    struct Program
    {
        Rendering::GraphicsPipelineId Pipeline{};
        Rendering::DescriptorSetLayoutDesc Layout{};
    };
    static bool PreparePipeline(Rendering::IDevice& device, Program& program, bool multisampled);

    Program m_SingleSample;
    Program m_Multisample;
};
}
