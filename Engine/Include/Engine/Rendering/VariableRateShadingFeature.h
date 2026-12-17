#pragma once

#include "Engine/Rendering/IRenderFeature.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/VariableRateShading.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace GameEngine::Rendering
{
struct ShaderMeta;
} // namespace GameEngine::Rendering

namespace GameEngine::Engine::Renderer
{

/// Configuration for adaptive and foveated Variable Rate Shading.
struct VariableRateShadingSettings
{
    bool Enabled = true;
    float VarianceThreshold = 0.12f;
    float MotionThreshold = 4.0f;
    float FoveationRadius = 0.0f;
    float FoveationPeripheryRate = 0.5f;
    uint32_t TileWidth = 16u;
    uint32_t TileHeight = 16u;
    bool Allow4x4 = false;
};

/// Generates per-tile content/motion-adaptive VRS rate images on Vulkan/compute
/// and caches separable foveated MTLRasterizationRateMap + compute unwarp on Metal.
class VariableRateShadingFeature : public IRenderFeature
{
  public:
    VariableRateShadingFeature();
    ~VariableRateShadingFeature() override;

    void OnDeviceRebuilt(Rendering::IDevice* device) override;
    void RequestPipelinesAhead(Rendering::IDevice& device);

    /// Declares the compute pass that classifies @p prevColor and optional
    /// @p motionVectors into an R8_UINT Khronos-encoded shading-rate image.
    Rendering::RenderGraph::RGTexture DeclareGeneratePass(
        Rendering::RenderGraph::RGFrame& frame,
        Rendering::IDevice& device,
        Rendering::RenderGraph::RGTexture prevColor,
        Rendering::RenderGraph::RGTexture motionVectors,
        uint32_t width,
        uint32_t height,
        const VariableRateShadingSettings& settings);

    /// Declares the compute unwarp pass that maps a physical Metal VRR target back to
    /// full-viewport linear screen coordinates, optionally compositing over @p backdropColor.
    Rendering::RenderGraph::RGTexture DeclareUnwarpPass(
        Rendering::RenderGraph::RGFrame& frame,
        Rendering::IDevice& device,
        const Rendering::IRasterizationRateMap& rateMap,
        Rendering::RenderGraph::RGTexture vrrColor,
        Rendering::RenderGraph::RGTexture vrrDepth,
        Rendering::RenderGraph::RGTexture backdropColor,
        Rendering::RenderGraph::RGTexture explicitOutput = {},
        const char* passName = "VRR.Unwarp",
        const char* outputName = "VRR.UnwarpedColor");

    /// Returns a cached radial foveated rasterization rate map when supported
    /// by @p device (Metal VRR), or nullptr when unsupported/disabled.
    Rendering::IRasterizationRateMap* AcquireFoveatedRateMap(
        Rendering::IDevice& device,
        uint32_t width,
        uint32_t height,
        const VariableRateShadingSettings& settings);

    bool IsReady() const { return m_ShaderLoaded; }
    bool IsUnwarpReady() const { return m_UnwarpLoaded; }
    bool EnsureUnwarpReady(Rendering::IDevice& device);

  private:
    bool EnsureResources(Rendering::IDevice& device);
    void ResetCachedResources();

    Rendering::IDevice* m_Device = nullptr;
    bool m_ShaderLoaded = false;
    bool m_UnwarpLoaded = false;
    bool m_LoadAttempted = false;
    std::unique_ptr<Rendering::ShaderMeta> m_Meta;
    Rendering::DescriptorSetLayoutDesc m_Set0Layout;
    Rendering::ComputePipelineId m_Pipeline;
    Rendering::SamplerHandle m_PointSampler;
    Rendering::SamplerHandle m_LinearSampler;

    std::unique_ptr<Rendering::ShaderMeta> m_UnwarpMeta;
    Rendering::DescriptorSetLayoutDesc m_UnwarpSet0Layout;
    Rendering::ComputePipelineId m_UnwarpPipeline;

    Rendering::RasterizationRateMapDesc m_CachedRateDesc;
    std::unique_ptr<Rendering::IRasterizationRateMap> m_RateMap;
    const Rendering::IRasterizationRateMap* m_CachedLutMap = nullptr;
    uint32_t m_CachedLutScreenW = 0u;
    uint32_t m_CachedLutScreenH = 0u;
    std::vector<float> m_CachedScreenToPhysicalLut;
};

} // namespace GameEngine::Engine::Renderer
