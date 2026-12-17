#pragma once

#include "Engine/Rendering/IRenderFeature.h"
#include "Engine/Rendering/WorldRadianceCache.h"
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

/// Input G-buffer + direct radiance + optional persistent hash grid and previous indirect radiance.
struct WorldRadianceCacheInputs
{
    Rendering::RenderGraph::RGTexture Depth{};
    Rendering::RenderGraph::RGTexture WorldPosDepth{};
    Rendering::RenderGraph::RGTexture WorldNormal{};
    Rendering::RenderGraph::RGTexture AlbedoMetallic{};
    Rendering::RenderGraph::RGTexture DirectLight{};
    Rendering::RenderGraph::RGTexture SceneColor{};
    Rendering::RenderGraph::RGTexture HZB{};
    Rendering::RenderGraph::RGTexture PrevIndirect{};
    Rendering::RenderGraph::RGBuffer HashGridBuffer{};
    Rendering::TlasSlotHandle TlasSlot{};
    Rendering::RenderGraph::RGAccelerationStructure TlasRG{};
    uint32_t HzbMipCount = 0u;
    uint32_t Width = 0u;
    uint32_t Height = 0u;
};

/// Indirect diffuse irradiance output + persistent hash-grid buffer + traced screen probes.
struct WorldRadianceCacheOutputs
{
    Rendering::RenderGraph::RGTexture IndirectLight{};
    Rendering::RenderGraph::RGBuffer HashGridBuffer{};
    Rendering::RenderGraph::RGBuffer ScreenProbeBuffer{};
    uint32_t ProbeGridWidth = 0u;
    uint32_t ProbeGridHeight = 0u;
};

/// World-space hash-grid radiance cache + L1 SH screen-space probe global illumination (GI-1.0).
class WorldRadianceCacheFeature : public IRenderFeature
{
  public:
    WorldRadianceCacheFeature();
    ~WorldRadianceCacheFeature() override;

    void OnDeviceRebuilt(Rendering::IDevice* device) override;
    void RequestPipelinesAhead(Rendering::IDevice& device, bool enableRayQuery = false);

    /// Declares optional GI.HashGridClear -> GI.HashGridInject -> GI.HashGridResolve
    /// -> GI.ScreenProbesTrace -> GI.ScreenProbesInterpolate.
    WorldRadianceCacheOutputs DeclarePasses(
        Rendering::RenderGraph::RGFrame& frame,
        Rendering::IDevice& device,
        const WorldRadianceCacheInputs& inputs,
        const WorldRadianceCacheSettings& settings,
        Rendering::RenderGraph::RGTexture explicitOutput = {});

    bool IsReady() const { return m_ShadersReady; }
    bool UsedRayQueryPath() const { return m_UsedRayQueryPath; }

  private:
    enum Program : size_t
    {
        HashGridInject = 0,
        HashGridResolve = 1,
        ScreenProbesTrace = 2,
        ScreenProbesInterpolate = 3,
        ScreenProbesTraceRT = 4,
        ProgramCount = 5,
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
