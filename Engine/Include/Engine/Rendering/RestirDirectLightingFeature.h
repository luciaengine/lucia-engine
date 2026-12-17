#pragma once

#include "Engine/Rendering/IRenderFeature.h"
#include "Engine/Rendering/RestirDirectLighting.h"
#include "Rendering/Core/AccelerationStructure.h"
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

/// Input G-buffer + LightBuffer + optional previous-frame state for ReSTIR DI.
struct RestirDiInputs
{
    Rendering::RenderGraph::RGTexture Depth{};
    Rendering::RenderGraph::RGTexture WorldPosDepth{};
    Rendering::RenderGraph::RGTexture NormalRoughness{};
    Rendering::RenderGraph::RGTexture AlbedoMetallic{};
    Rendering::RenderGraph::RGBuffer LightBuffer{};
    uint64_t LightBufferBytes = 0u;
    Rendering::RenderGraph::RGBuffer PrevReservoirs{};
    Rendering::RenderGraph::RGTexture PrevDepth{};
    Rendering::RenderGraph::RGTexture PrevWorldPosDepth{};
    Rendering::RenderGraph::RGTexture PrevNormalRoughness{};
    Rendering::RenderGraph::RGTexture ShadowVisibilityMask{};
    Rendering::TlasSlotHandle TlasSlot{};
    Rendering::RenderGraph::RGAccelerationStructure TlasRG{};
    uint32_t Width = 0u;
    uint32_t Height = 0u;
};

/// Direct lighting image + finalized reservoir buffer produced for temporal propagation.
struct RestirDiOutputs
{
    Rendering::RenderGraph::RGTexture DirectLighting{};
    Rendering::RenderGraph::RGBuffer Reservoirs{};
};

/// Spatiotemporal ReSTIR Direct Illumination + À-Trous bilateral denoiser feature.
class RestirDirectLightingFeature : public IRenderFeature
{
  public:
    RestirDirectLightingFeature();
    ~RestirDirectLightingFeature() override;

    void OnDeviceRebuilt(Rendering::IDevice* device) override;
    void RequestPipelinesAhead(Rendering::IDevice& device, bool enableRayQuery, bool enableDenoise);

    /// Declares Initial (+ Temporal) -> optional Spatial -> Resolve -> optional 2-step Denoise.
    RestirDiOutputs DeclarePasses(
        Rendering::RenderGraph::RGFrame& frame,
        Rendering::IDevice& device,
        const RestirDiInputs& inputs,
        const RestirDiSettings& settings,
        Rendering::RenderGraph::RGTexture explicitOutput = {},
        Rendering::RenderGraph::RGBuffer explicitReservoirsOut = {});

    bool IsReady() const { return m_ShadersReady; }

  private:
    enum Program : size_t
    {
        Initial = 0,
        Spatial = 1,
        Resolve = 2,
        Denoise = 3,
        InitialRT = 4,
        ResolveRT = 5,
        ProgramCount = 6,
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
    bool m_RtShadersReady = false;
    std::array<ComputeProgram, ProgramCount> m_Programs{};
    Rendering::SamplerHandle m_PointSampler{};
};

} // namespace GameEngine::Engine::Renderer
