#pragma once

#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Rendering/Core/Handle.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"

#include <string>

namespace GameEngine::Rendering
{
class IDevice;
} // namespace GameEngine::Rendering

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

/// Per-view RenderGraph node rendering branched GPU lightning bolts (`Shaders/lightning_bolt.shaderpkg`)
/// additively into the HDR scene color buffer (`output`, default `VolumetricClouds`) against `View.DepthResolved`.
class LightningBoltNode final : public IRenderPipelineNode
{
  public:
    ~LightningBoltNode() override;

    const char* GetTypeName() const override { return "LightningBolt"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void DeclareForView(ViewDeclare& d) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;

  private:
    bool EnsurePipeline(Rendering::IDevice& device);

    std::string m_Id;
    std::string m_OutputRef = "VolumetricClouds";
    std::string m_DepthRef = Names::View::DepthResolved;
    std::string m_ViewParamsRef = Names::Res::ViewParams;
    std::string m_ExposureRef = Names::Res::ExposureHistory;

    Rendering::IDevice* m_PipelineDevice = nullptr;
    Rendering::GraphicsPipelineId m_PipelineId{};
    Rendering::SamplerHandle m_DepthSampler{};
    Rendering::DescriptorSetLayoutDesc m_Set0Layout{};
    Rendering::DescriptorSetDesc m_Set0Desc{};
    bool m_PipelineAttempted = false;
    bool m_PipelineReady = false;
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
