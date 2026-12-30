#pragma once

#include "Engine/Rendering/LensSnow.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Rendering/Core/Handle.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Types/FlatMap.h"

#include <string>

namespace GameEngine::Rendering
{
class IDevice;
} // namespace GameEngine::Rendering

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

// Per-view RenderGraph node wiring the GPU-instanced 3D rain streak & ground splash draw
// (Shaders/rain_streaks.shaderpkg). Reads ViewParams, View.DepthResolved, LightBuffer, IBL
// irradiance cube + EnvData, and uSceneColor (refraction + size), drawing additive rain streaks
// and splashes into output when RainSettingsEffect is active with positive RainIntensity.
class RainStreaksNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "RainStreaks"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void Declare(RenderPipelineInstance& instance, const PipelineDeclareContext& ctx) override;
    void DeclareForView(ViewDeclare& d) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;

  private:
    bool EnsurePipeline(Rendering::IDevice& device);
    bool EnsureParticlePipeline(Rendering::IDevice& device);
    bool EnsureCrystalPipeline(Rendering::IDevice& device);
    bool EnsurePowderPipeline(Rendering::IDevice& device);

    std::string m_Id;
    std::string m_InputRef = Names::Res::SceneColor;
    std::string m_OutputRef = Names::View::Resolve;
    std::string m_DepthRef = Names::View::DepthResolved;
    std::string m_ViewParamsRef = Names::Res::ViewParams;
    std::string m_LightBufferRef = Names::Res::LightBuffer;

    Rendering::IDevice* m_PipelineDevice = nullptr;
    Rendering::GraphicsPipelineId m_PipelineId{};
    Rendering::DescriptorSetLayoutDesc m_Set0Layout{};
    Rendering::DescriptorSetDesc m_Set0Desc{};
    bool m_PipelineAttempted = false;
    bool m_PipelineReady = false;

    Rendering::GraphicsPipelineId m_ParticlePipelineId{};
    Rendering::DescriptorSetLayoutDesc m_ParticleSet0Layout{};
    Rendering::DescriptorSetDesc m_ParticleSet0Desc{};
    bool m_ParticlePipelineAttempted = false;
    bool m_ParticlePipelineReady = false;

    Rendering::GraphicsPipelineId m_CrystalPipelineId{};
    Rendering::DescriptorSetLayoutDesc m_CrystalSet0Layout{};
    Rendering::DescriptorSetDesc m_CrystalSet0Desc{};
    bool m_CrystalPipelineAttempted = false;
    bool m_CrystalPipelineReady = false;

    Rendering::GraphicsPipelineId m_PowderPipelineId{};
    Rendering::DescriptorSetLayoutDesc m_PowderSet0Layout{};
    Rendering::DescriptorSetDesc m_PowderSet0Desc{};
    bool m_PowderPipelineAttempted = false;
    bool m_PowderPipelineReady = false;

    FlatMap<uint32_t, LensSnow> m_LensSnow;
    float m_DeltaTimeSeconds = 1.0f / 60.0f;
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
