#pragma once

#include "Engine/Rendering/AdaptiveVoxelOit.h"
#include "Engine/Rendering/IRenderFeature.h"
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

/// Adaptive Voxel-Based Order-Independent Transparency (UAV atomics only).
class AdaptiveVoxelOitFeature : public IRenderFeature
{
  public:
    AdaptiveVoxelOitFeature();
    ~AdaptiveVoxelOitFeature() override;

    void OnDeviceRebuilt(Rendering::IDevice* device) override;
    void RequestPipelinesAhead(Rendering::IDevice& device);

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
        ProgramCount = 3,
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
