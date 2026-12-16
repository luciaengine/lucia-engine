#pragma once

#include "Engine/Rendering/IRenderFeature.h"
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

/// Inputs for generating an automatic R8_UNORM temporal reactive mask.
struct ReactiveMaskInputs
{
    Rendering::RenderGraph::RGTexture CurrentColor{};
    Rendering::RenderGraph::RGTexture OpaqueColor{};
    Rendering::RenderGraph::RGTexture MotionVectors{};
    Rendering::RenderGraph::RGTexture Depth{};
    uint32_t Width = 0u;
    uint32_t Height = 0u;
    float MotionScale = 0.08f;
    float TransWeight = 1.15f;
    float EmissiveThreshold = 2.0f;
    float EmissiveScale = 0.18f;
};

/// Generates a per-pixel R8_UNORM reactive mask from transparent color deltas, fast motion, and emissive spikes.
class ReactiveMaskFeature final : public IRenderFeature
{
  public:
    ReactiveMaskFeature();
    ~ReactiveMaskFeature() override;

    void OnDeviceRebuilt(Rendering::IDevice* device) override;
    void RequestPipelinesAhead(Rendering::IDevice& device);

    Rendering::RenderGraph::RGTexture DeclarePass(
        Rendering::RenderGraph::RGFrame& frame,
        Rendering::IDevice& device,
        const ReactiveMaskInputs& inputs,
        Rendering::RenderGraph::RGTexture explicitOutput = {});

    bool IsReady() const { return m_ShadersReady; }

  private:
    bool EnsureResources(Rendering::IDevice& device);
    void ResetCachedResources();

    Rendering::IDevice* m_Device = nullptr;
    bool m_LoadAttempted = false;
    bool m_ShadersReady = false;
    Rendering::ComputePipelineId m_Pipeline{};
    std::unique_ptr<Rendering::ShaderMeta> m_Meta;
    Rendering::DescriptorSetLayoutDesc m_Set0Layout{};
    Rendering::SamplerHandle m_PointSampler{};
};

} // namespace GameEngine::Engine::Renderer
