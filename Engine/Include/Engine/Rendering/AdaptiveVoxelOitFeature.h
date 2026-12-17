#pragma once

#include "Engine/Rendering/AdaptiveVoxelOit.h"
#include "Engine/Rendering/IRenderFeature.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"

#include <array>
#include <cstdint>
#include <memory>
#include <span>

namespace GameEngine::Rendering
{
struct ShaderMeta;
}

namespace GameEngine::Engine::Renderer
{

/// Transparent render layer input for GPU fragment capture into AVBOIT.
struct AvboitLayerInput
{
    Rendering::RenderGraph::RGTexture Color{};
    Rendering::RenderGraph::RGTexture Depth{};
    float FallbackDepthFactor = 0.99f;
};

/// Adaptive Voxel-Based Order-Independent Transparency (UAV atomics only).
class AdaptiveVoxelOitFeature : public IRenderFeature
{
  public:
    AdaptiveVoxelOitFeature();
    ~AdaptiveVoxelOitFeature() override;

    void OnDeviceRebuilt(Rendering::IDevice* device) override;
    void RequestPipelinesAhead(Rendering::IDevice& device);

    /// Captures one or more pre-blended transparent layers into a packed AvboitFragment buffer.
    Rendering::RenderGraph::RGBuffer DeclareLayerCapturePasses(
        Rendering::RenderGraph::RGFrame& frame,
        Rendering::IDevice& device,
        std::span<const AvboitLayerInput> layers,
        Rendering::RenderGraph::RGTexture opaqueDepth,
        uint32_t width,
        uint32_t height,
        float nearPlane,
        float farPlane,
        float minOpacity = 1e-4f,
        uint32_t* outFragmentCount = nullptr);

    /// Declares Clear -> Bounds -> Accumulate -> Resolve over @p fragmentBuffer and
    /// returns the composited RGBA16F output (or @p opaqueColor when disabled/empty).
    Rendering::RenderGraph::RGTexture DeclarePasses(
        Rendering::RenderGraph::RGFrame& frame,
        Rendering::IDevice& device,
        Rendering::RenderGraph::RGTexture opaqueColor,
        Rendering::RenderGraph::RGTexture opaqueDepth,
        Rendering::RenderGraph::RGBuffer fragmentBuffer,
        uint32_t fragmentCount,
        uint32_t width,
        uint32_t height,
        float nearPlane,
        float farPlane,
        const AvboitSettings& settings,
        Rendering::RenderGraph::RGTexture explicitOutput = {});

    bool IsReady() const { return m_ShadersReady; }

  private:
    enum Program : size_t
    {
        Bounds = 0,
        Accumulate = 1,
        Resolve = 2,
        Capture = 3,
        ProgramCount = 4,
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
