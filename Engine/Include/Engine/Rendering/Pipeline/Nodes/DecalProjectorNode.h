#pragma once

#include "Engine/Rendering/Decals/MeshDecalRuntime.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Rendering/Core/Device.h"

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
class DecalProjectorNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "DecalProjector"; }
    bool Initialize(std::string, std::string, std::string*) override { return true; }
    void Declare(RenderPipelineInstance& instance, const PipelineDeclareContext& ctx) override;
    void DeclareForView(ViewDeclare& view) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;

  private:
    struct Program
    {
        Rendering::GraphicsPipelineId Pipeline{};
        Rendering::GraphicsPipelineId SurfacePipeline{};
        Rendering::DescriptorSetLayoutDesc Layout{};
    };
    static bool PreparePipeline(Rendering::IDevice& device, Program& program, bool multisampled);
    static bool PrepareMeshDecalPipeline(Rendering::IDevice& device, Program& program, const char* package,
                                         bool skinned, bool mask);
    bool PrepareMeshDecalPipelines(Rendering::IDevice& device);

    Program m_SingleSample;
    Program m_Multisample;
    Program m_MeshDecalColorStatic;
    Program m_MeshDecalColorSkinned;
    Program m_MeshDecalMaskStatic;
    Program m_MeshDecalMaskSkinned;
    bool m_MeshDecalPipelinesReady = false;
    MeshDecalRuntime m_MeshDecalRuntime;
};
}
