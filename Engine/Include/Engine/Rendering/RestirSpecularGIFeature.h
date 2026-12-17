#pragma once

#include "Engine/Rendering/IRenderFeature.h"
#include "Engine/Rendering/RestirSpecularGI.h"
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

/// Input G-buffer + scene color + optional hash-grid & history for ReSTIR Specular GI.
struct RestirSpecularGIInputs
{
    Rendering::RenderGraph::RGTexture Depth{};
    Rendering::RenderGraph::RGTexture WorldPosDepth{};
    Rendering::RenderGraph::RGTexture NormalRoughness{};
    Rendering::RenderGraph::RGTexture AlbedoMetallic{};
    Rendering::RenderGraph::RGTexture SceneColor{};
    Rendering::RenderGraph::RGTexture MotionVectors{};
    Rendering::RenderGraph::RGBuffer HashGridBuffer{};
    uint64_t HashGridBytes = 0u;
    Rendering::RenderGraph::RGBuffer PrevReservoirs{};
    Rendering::RenderGraph::RGTexture PrevDepth{};
    Rendering::RenderGraph::RGTexture PrevWorldPosDepth{};
    Rendering::RenderGraph::RGTexture PrevNormalRoughness{};
    Rendering::TlasSlotHandle TlasSlot{};
    Rendering::RenderGraph::RGAccelerationStructure TlasRG{};
    uint32_t Width = 0u;
    uint32_t Height = 0u;
};

/// Glossy/specular indirect lighting texture + reservoir buffer for temporal propagation.
struct RestirSpecularGIOutputs
{
    Rendering::RenderGraph::RGTexture SpecularRadiance{};
    Rendering::RenderGraph::RGBuffer Reservoirs{};
};

/// 1-spp GGX VNDF ReSTIR Specular / Glossy GI feature (screen-space + hash-grid hybrid).
class RestirSpecularGIFeature : public IRenderFeature
{
  public:
    RestirSpecularGIFeature();
    ~RestirSpecularGIFeature() override;

    void OnDeviceRebuilt(Rendering::IDevice* device) override;
    void RequestPipelinesAhead(Rendering::IDevice& device, bool enableSpatial, bool enableRayQuery = false);

    /// Declares ReSTIRSpec.Trace -> optional ReSTIRSpec.Reuse -> ReSTIRSpec.Resolve.
    RestirSpecularGIOutputs DeclarePasses(
        Rendering::RenderGraph::RGFrame& frame,
        Rendering::IDevice& device,
        const RestirSpecularGIInputs& inputs,
        const RestirSpecularSettings& settings,
        Rendering::RenderGraph::RGTexture explicitOutput = {},
        Rendering::RenderGraph::RGBuffer explicitReservoirsOut = {});

    bool IsReady() const { return m_ShadersReady; }
    bool UsedRayQueryPath() const { return m_UsedRayQueryPath; }

  private:
    enum Program : size_t
    {
        Trace = 0,
        Reuse = 1,
        Resolve = 2,
        TraceRT = 3,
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
    bool m_RtShadersReady = false;
    bool m_UsedRayQueryPath = false;
    std::array<ComputeProgram, ProgramCount> m_Programs{};
    Rendering::SamplerHandle m_PointSampler{};
};

} // namespace GameEngine::Engine::Renderer
