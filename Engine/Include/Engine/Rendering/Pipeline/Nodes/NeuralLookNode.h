#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Materials/Shader/ShaderMeta.h"

#include <memory>
#include <string>
#include <vector>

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

    std::string m_WeightsName;
    std::string m_InputKey = "HDRPathTrace";
    std::string m_DepthKey = "View.DepthResolved";
    std::string m_NormalRoughnessKey = "View.WorldNormalRoughness";
    std::string m_ExposureKey = "ExposureHistory";
    std::string m_OutputKey = "HDRNeuralLook";

    struct Kernel
    {
        Rendering::ComputePipelineId Pipeline{};
        Rendering::ShaderMeta Meta;
        Rendering::DescriptorSetLayoutDesc Set0Layout{};
    };

    bool m_LoadAttempted = false;
    std::shared_ptr<const Kernel> m_Context;
    std::shared_ptr<const Kernel> m_Effect;
    std::vector<uint16_t> m_Weights;
    uint64_t m_WeightsKey = 0;
    RenderGraph::RGBuffer m_FrameWeights{};
    RenderGraph::RGFrameStamp m_WeightsFrame;
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
