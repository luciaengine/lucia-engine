#pragma once

#include "Engine/Rendering/IRenderFeature.h"
#include "Engine/Rendering/SubsurfaceScattering.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"

#include <cstdint>
#include <memory>

namespace GameEngine::Rendering
{
struct ShaderMeta;
}

namespace GameEngine::Engine::Renderer
{

/// Separable two-pass Burley/Jimenez Screen-Space Subsurface Scattering feature.
class SubsurfaceScatteringFeature : public IRenderFeature
{
  public:
    SubsurfaceScatteringFeature();
    ~SubsurfaceScatteringFeature() override;

    void OnDeviceRebuilt(Rendering::IDevice* device) override;
    void RequestPipelinesAhead(Rendering::IDevice& device);

    /// Declares separable H + V compute passes over @p sceneColor, depth-stopping against
    /// @p depth and masked by optional @p sssMask (.rgb = MFP tint, .a = strength).
    Rendering::RenderGraph::RGTexture DeclareSeparablePasses(
        Rendering::RenderGraph::RGFrame& frame,
        Rendering::IDevice& device,
        Rendering::RenderGraph::RGTexture sceneColor,
        Rendering::RenderGraph::RGTexture depth,
        Rendering::RenderGraph::RGTexture sssMask,
        uint32_t width,
        uint32_t height,
        float projScaleX,
        float projScaleY,
        float nearPlane,
        float farPlane,
        const SubsurfaceScatteringSettings& settings,
        Rendering::RenderGraph::RGTexture explicitOutput = {});

    bool IsReady() const { return m_ShaderLoaded; }

  private:
    bool EnsureResources(Rendering::IDevice& device);
    void ResetCachedResources();

    Rendering::IDevice* m_Device = nullptr;
    bool m_ShaderLoaded = false;
    bool m_LoadAttempted = false;
    std::unique_ptr<Rendering::ShaderMeta> m_Meta;
    Rendering::DescriptorSetLayoutDesc m_Set0Layout{};
    Rendering::ComputePipelineId m_Pipeline{};
    Rendering::SamplerHandle m_PointSampler{};
};

} // namespace GameEngine::Engine::Renderer
