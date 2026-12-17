#pragma once

#include "Engine/Rendering/IRenderFeature.h"
#include "Engine/Rendering/SpatiotemporalDenoiser.h"
#include "Rendering/Core/Device.h"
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

/// Input noisy radiance + G-buffer + optional motion vectors & previous-frame history for SVGF.
struct SpatiotemporalDenoiserInputs
{
    Rendering::RenderGraph::RGTexture NoisyInput{};
    Rendering::RenderGraph::RGTexture Depth{};
    Rendering::RenderGraph::RGTexture WorldPosDepth{};
    Rendering::RenderGraph::RGTexture NormalRoughness{};
    Rendering::RenderGraph::RGTexture MotionVectors{};
    Rendering::RenderGraph::RGTexture PrevColor{};
    Rendering::RenderGraph::RGTexture PrevMoments{};
    Rendering::RenderGraph::RGTexture PrevDepth{};
    Rendering::RenderGraph::RGTexture PrevWorldPosDepth{};
    Rendering::RenderGraph::RGTexture PrevNormalRoughness{};
    uint32_t Width = 0u;
    uint32_t Height = 0u;
};

/// Temporally accumulated + À-Trous spatially filtered outputs for current frame and next-frame history.
struct SpatiotemporalDenoiserOutputs
{
    Rendering::RenderGraph::RGTexture DenoisedColor{};
    Rendering::RenderGraph::RGTexture TemporalColor{};
    Rendering::RenderGraph::RGTexture Moments{};
};

/// Shared SVGF / ReBLUR-style spatiotemporal variance-guided denoiser feature.
class SpatiotemporalDenoiserFeature : public IRenderFeature
{
  public:
    SpatiotemporalDenoiserFeature();
    ~SpatiotemporalDenoiserFeature() override;

    void OnDeviceRebuilt(Rendering::IDevice* device) override;
    void RequestPipelinesAhead(Rendering::IDevice& device, uint32_t atrousIterations);

    /// Declares SVGF.Temporal -> N x SVGF.Atrous passes (N = AtrousIterations).
    SpatiotemporalDenoiserOutputs DeclarePasses(
        Rendering::RenderGraph::RGFrame& frame,
        Rendering::IDevice& device,
        const SpatiotemporalDenoiserInputs& inputs,
        const SpatiotemporalDenoiserSettings& settings,
        Rendering::RenderGraph::RGTexture explicitDenoisedOut = {},
        Rendering::RenderGraph::RGTexture explicitTemporalOut = {},
        Rendering::RenderGraph::RGTexture explicitMomentsOut = {});

    bool IsReady() const { return m_ShadersReady; }

  private:
    enum Program : size_t
    {
        Temporal = 0,
        Atrous = 1,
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
};

} // namespace GameEngine::Engine::Renderer
