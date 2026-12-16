#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Particles/ParticleMediaGrid.h"

#include <string>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

// Per-view volumetric particle media grid node (Beer-Lambert extinction +
// Henyey-Greenstein phase function matching particle_media_raymarch.frag).
// Remains inactive with zero graph cost until populated or configured active.
class ParticleMediaNode final : public IRenderPipelineNode
{
  public:
    ~ParticleMediaNode() override;
    const char* GetTypeName() const override { return "ParticleMedia"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void Declare(RenderPipelineInstance& instance, const PipelineDeclareContext& ctx) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;
    void DeclareForView(ViewDeclare& d) override;

    Rendering::ParticleMediaGrid& Grid() { return m_Grid; }
    const Rendering::ParticleMediaGrid& Grid() const { return m_Grid; }
    void SetEnabled(bool enabled) { m_Enabled = enabled; }
    bool IsEnabled() const { return m_Enabled; }
    bool HasPipeline() const { return m_Pipeline.IsValid(); }

  private:
    void EnsureResources(Rendering::IDevice* device);

    std::string m_Id;
    std::string m_OutputKey = "VolumetricClouds";
    bool m_Enabled = false;
    bool m_UsedWorldStamps = false;
    Rendering::ParticleMediaGrid m_Grid;

    bool m_LoadAttempted = false;
    Rendering::IDevice* m_Device = nullptr;
    Rendering::GraphicsPipelineId m_Pipeline{};
    Rendering::DescriptorSetDesc m_Set0{.debugName = "ParticleMedia.Set0", .transient = true};
    Rendering::SamplerHandle m_LinearSampler{};
    Rendering::SamplerHandle m_PointSampler{};
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
