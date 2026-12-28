#pragma once

#include "Engine/Rendering/IRenderFeature.h"
#include "Engine/Rendering/TemporalSuperResolution.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/PassPhase.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"

#include <array>
#include <cstdint>
#include <memory>

namespace GameEngine::Rendering
{
struct ShaderMeta;
}

namespace GameEngine::Engine::Renderer
{

/// Low-res HDR color + depth + optional motion/reactive + previous history inputs for TSR.
struct TemporalSuperResolutionInputs
{
    Rendering::RenderGraph::RGTexture ColorInput{};
    Rendering::RenderGraph::RGTexture DepthInput{};
    Rendering::RenderGraph::RGTexture MotionVectors{};
    Rendering::RenderGraph::RGTexture ReactiveMask{};
    Rendering::RenderGraph::RGTexture PrevHistory{};
    uint32_t RenderWidth = 0u;
    uint32_t RenderHeight = 0u;
    uint32_t OutputWidth = 0u;
    uint32_t OutputHeight = 0u;
    bool HasCameraMatrices = false;
    glm::mat4 InvViewProj = glm::mat4(1.0f);
    glm::mat4 PrevViewProj = glm::mat4(1.0f);
};

/// Final upscaled output (RCAS sharpened when enabled) + unsharpened temporal history.
struct TemporalSuperResolutionOutputs
{
    Rendering::RenderGraph::RGTexture UpscaledColor{};
    Rendering::RenderGraph::RGTexture HistoryColor{};
};

/// Cross-platform Temporal Super-Resolution + Reactive Mask + RCAS compute feature.
class TemporalSuperResolutionFeature : public IRenderFeature
{
  public:
    TemporalSuperResolutionFeature();
    ~TemporalSuperResolutionFeature() override;

    void OnDeviceRebuilt(Rendering::IDevice* device) override;
    Rendering::PipelineBuildState RequestPipelinesAhead(Rendering::IDevice& device, bool enableRcas);

    /// Declares TSR.Resolve -> optional TSR.RCAS passes.
    TemporalSuperResolutionOutputs DeclarePasses(
        Rendering::RenderGraph::RGFrame& frame,
        Rendering::IDevice& device,
        const TemporalSuperResolutionInputs& inputs,
        const TemporalSuperResolutionSettings& settings,
        Rendering::RenderGraph::RGTexture explicitUpscaledOut = {},
        Rendering::RenderGraph::RGTexture explicitHistoryOut = {},
        int32_t passPhase = Rendering::PassPhase::kDefault);

    bool EnsureReady(Rendering::IDevice& device) { return EnsureResources(device); }
    bool IsReady() const { return m_ShadersReady; }

  private:
    enum Program : size_t
    {
        Resolve = 0,
        Rcas = 1,
        ProgramCount = 2,
    };

    struct ComputeProgram
    {
        Rendering::ComputePipelineId Pipeline{};
        std::unique_ptr<Rendering::ShaderMeta> Meta;
        Rendering::DescriptorSetLayoutDesc Set0Layout{};
    };

    bool EnsureResources(Rendering::IDevice& device);
    void ResetCachedResources();

    Rendering::IDevice* m_Device = nullptr;
    bool m_LoadAttempted = false;
    bool m_ShadersReady = false;
    std::array<ComputeProgram, ProgramCount> m_Programs{};
    Rendering::SamplerHandle m_PointSampler{};
    Rendering::SamplerHandle m_LinearSampler{};
};

} // namespace GameEngine::Engine::Renderer
