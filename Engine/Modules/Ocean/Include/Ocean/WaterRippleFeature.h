#pragma once

#include "Engine/Rendering/IRenderFeature.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Ocean/WaterRippleSimulation.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Handle.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Types/FlatMap.h"

#include <cstdint>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer
{
class RenderServices;
struct RainWaterGrid;
namespace Pipeline
{
struct ViewDeclare;
}
}

namespace GameEngine::Ocean
{

struct PoolRainResponse
{
    float Rate = 8.0f;
    float Radius = 0.16f;
    float Strength = 0.035f;

    float Probability(const WaterRipplePoolDesc& desc) const;
    float SizeScale() const;
    float StrengthScale() const;
};

struct WaterRipplePoolSnapshot
{
    uint64_t EntityBits = 0u;
    WaterRipplePoolDesc Desc{};
    float WaterY = 0.0f;
    float NormalStrength = 2.0f;
    float InteractionHeightBand = 1.0f;
    bool RenderStandaloneSurface = true;
    PoolRainResponse Rain{};
    bool LakeRain = false;
};

struct WaterRippleImpulse
{
    float FromX = 0.0f;
    float FromZ = 0.0f;
    float ToX = 0.0f;
    float ToZ = 0.0f;
    float WorldY = 0.0f;
    float RadiusMeters = 0.35f;
    float Strength = 0.08f;
    bool IsTrail = false;
    uint64_t RainTarget = 0;
    float DropDiameter = 0;
};

struct WaterRippleGpuBinding
{
    Rendering::RenderGraph::RGTexture Texture{};
    Rendering::TextureHandle Handle{};
    /// (minX, minZ, 1 / spanX, 1 / spanZ)
    Mathematics::Vector4 BoundsXZ{0.0f, 0.0f, 0.0f, 0.0f};
    /// (waterY, maxAmplitude, normalStrength, peakAmplitude)
    Mathematics::Vector4 WaterParams{0.0f, 0.25f, 2.0f, 0.0f};
    float InteractionHeightBand = 1.0f;
    uint64_t Revision = 0u;
    bool UploadedThisFrame = false;
    bool RenderStandaloneSurface = true;
};

/// Per-world shallow-water pool ripple feature: manages WaterRippleSimulation instances keyed by
/// (worldId, poolEntityBits), steps active pools, skips quiescent pools, uploads RGBA8_UNORM
/// normal+height textures lazily via RenderGraph, and renders active pools into the view.
class WaterRippleFeature final : public Engine::Renderer::IRenderFeature
{
public:
    ~WaterRippleFeature() override = default;

    void SyncPools(Engine::Renderer::RenderServices& services, uint64_t worldId,
                   std::span<const WaterRipplePoolSnapshot> pools,
                   std::span<const WaterRippleImpulse> impulses,
                   float deltaSeconds);
    void ClearWorld(uint64_t worldId);

    bool InjectSplash(uint64_t worldId, float worldX, float worldY, float worldZ,
                      float radiusMeters, float strength);
    bool InjectPoolSplash(uint64_t worldId, uint64_t poolEntityBits, float worldX, float worldZ,
                          float radiusMeters, float strength);
    bool ClearPoolRipples(uint64_t worldId, uint64_t poolEntityBits);
    float SampleHeightWorld(uint64_t worldId, uint64_t poolEntityBits, float worldX, float worldZ) const;
    float SampleAnyHeightWorld(uint64_t worldId, float worldX, float worldY, float worldZ) const;
    uint64_t GetRevision(uint64_t worldId, uint64_t poolEntityBits) const;
    bool HasPool(uint64_t worldId, uint64_t poolEntityBits) const;
    bool HasPoolsInWorld(uint64_t worldId) const;
    bool ResolveRainResponse(uint64_t worldId, float x, float y, float z, float selection,
                             float& diameter, float& strength) const;
    void ApplyRainContacts(uint64_t worldId, Engine::Renderer::RainWaterGrid& grid) const;

    bool DeclareUploadRG(Rendering::RenderGraph::RGFrame& frame, uint64_t worldId,
                         uint64_t poolEntityBits, WaterRippleGpuBinding& outBinding);
    bool DeclareAllUploadsRG(Rendering::RenderGraph::RGFrame& frame, uint64_t worldId,
                             std::vector<WaterRippleGpuBinding>& outBindings);
    bool DeclareActivePoolsForWorldRG(Rendering::RenderGraph::RGFrame& frame, uint64_t worldId,
                                      const Mathematics::Vector3& focusPosWS, uint32_t maxPools,
                                      std::vector<WaterRippleGpuBinding>& outBindings);
    bool DeclareActivePoolForWorldRG(Rendering::RenderGraph::RGFrame& frame, uint64_t worldId,
                                     const Mathematics::Vector3& focusPosWS, WaterRippleGpuBinding& outBinding);

    /// Pre-warms the shallow-water pool graphics pipeline for `formats`.
    void RequestPoolRenderPipeline(Rendering::IDevice& device, const Rendering::PipelineFormatKey& formats);
    /// Uploads active pools for `d.View.worldId` and renders their displaced shallow-water surfaces
    /// into `d.ViewColor` (depth-tested against `d.ViewDepth`).
    void DeclarePoolsRenderRG(Engine::Renderer::Pipeline::ViewDeclare& d);

private:
    struct PoolKey
    {
        uint64_t WorldId = 0u;
        uint64_t EntityBits = 0u;
        auto operator<=>(const PoolKey&) const = default;
    };

    struct PoolState
    {
        WaterRippleSimulation Sim;
        float WaterY = 0.0f;
        float NormalStrength = 2.0f;
        float InteractionHeightBand = 1.0f;
        bool RenderStandaloneSurface = true;
        PoolRainResponse Rain{};
        uint64_t ConfigDigest = 0u;
        uint64_t Revision = 0u;
        uint64_t UploadedRevision = 0u;
        std::vector<uint8_t> PendingRgba;
        std::string PoolName;
        Rendering::TextureHandle LastPhysicalHandle{};
    };

    bool DeclarePoolUploadLocked(Rendering::RenderGraph::RGFrame& frame, Rendering::IDevice& device,
                                 PoolState& state, WaterRippleGpuBinding& outBinding);
    bool EnsureRenderPipeline(Rendering::IDevice& device);

    Engine::Renderer::RenderServices* m_Services = nullptr;
    mutable std::mutex m_Mutex;
    FlatMap<PoolKey, PoolState> m_Pools;

    Rendering::IDevice* m_PipelineDevice = nullptr;
    Rendering::GraphicsPipelineId m_PoolPipelineId{};
    Rendering::DescriptorSetDesc m_PoolSet0Desc{};
    bool m_PipelineAttempted = false;
    bool m_PipelineReady = false;
};

} // namespace GameEngine::Ocean
