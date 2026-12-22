#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Materials/Shader/ShaderMeta.h"

#include <memory>
#include <string>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

/// Real-time GPU neural relighting and micro-detail enhancement pass driven by
/// NeuralLookEffect. Uses VK_KHR_cooperative_matrix (16x16x16 FP16->FP32 WMMA)
/// when supported and falls back to scalar FP32 otherwise. Zero-cost passthrough
/// when disabled.
class NeuralLookNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "NeuralLook"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void Declare(RenderPipelineInstance& instance, const PipelineDeclareContext& ctx) override;
    void DeclareForView(ViewDeclare& d) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;

  private:
    void LoadResources(GameEngine::Rendering::IDevice* device);

    std::string m_Id;
    std::string m_InputKey = "HDRPathTrace";
    std::string m_DepthKey = "View.DepthResolved";
    std::string m_NormalRoughnessKey = "View.WorldNormalRoughness";
    std::string m_ExposureKey = "ExposureHistory";
    std::string m_OutputKey = "HDRNeuralLook";

    bool m_LoadAttempted = false;
    bool m_Ready = false;
    bool m_UsingWmma = false;
    GameEngine::Rendering::ComputePipelineId m_ContextPipeline{};
    std::unique_ptr<GameEngine::Rendering::ShaderMeta> m_ContextMeta;
    GameEngine::Rendering::DescriptorSetLayoutDesc m_ContextSet0Layout{};
    GameEngine::Rendering::ComputePipelineId m_Pipeline{};
    std::unique_ptr<GameEngine::Rendering::ShaderMeta> m_Meta;
    GameEngine::Rendering::DescriptorSetLayoutDesc m_Set0Layout{};
    GameEngine::Rendering::BufferHandle m_WeightsBuffer{};
    GameEngine::Rendering::SamplerHandle m_PointSampler{};
    GameEngine::Rendering::SamplerHandle m_LinearSampler{};
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
