#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Materials/Shader/ShaderMeta.h"

#include <array>
#include <memory>
#include <string>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

/// Spatially-varying bilateral-grid local exposure compute pass driven by
/// LocalExposureEffect and the view's ExposureHistory state.
class LocalExposureNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "LocalExposure"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void Declare(RenderPipelineInstance& instance, const PipelineDeclareContext& ctx) override;
    void DeclareForView(ViewDeclare& d) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;

  private:
    enum Program : size_t
    {
        Grid = 0,
        Blur = 1,
        Apply = 2,
        ProgramCount = 3,
    };

    struct ComputeProgram
    {
        GameEngine::Rendering::ComputePipelineId Pipeline{};
        std::unique_ptr<GameEngine::Rendering::ShaderMeta> Meta;
        GameEngine::Rendering::DescriptorSetLayoutDesc Set0Layout{};
    };

    void LoadShaders(GameEngine::Rendering::IDevice* device);

    std::string m_Id;
    std::string m_InputKey = "HDRMotionBlur";
    std::string m_ExposureKey = "ExposureHistory";
    std::string m_OutputKey = "HDRLocalExposure";
    bool m_LoadAttempted = false;
    bool m_ShadersReady = false;
    std::array<ComputeProgram, ProgramCount> m_Programs{};
    GameEngine::Rendering::SamplerHandle m_PointSampler{};
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
