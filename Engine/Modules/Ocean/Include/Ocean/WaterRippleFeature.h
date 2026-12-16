#pragma once

#include "Engine/Rendering/IRenderFeature.h"
#include "Mathematics/Vector4.h"
#include "Ocean/WaterRippleSimulation.h"
#include "Rendering/Core/Handle.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"

#include <cstdint>
#include <map>
#include <mutex>
#include <span>
#include <vector>

namespace GameEngine::Engine::Renderer
{
class RenderServices;
}

namespace GameEngine::Ocean
{

struct WaterRipplePoolSnapshot
{
    uint64_t EntityBits = 0u;
    WaterRipplePoolDesc Desc{};
    float WaterY = 0.0f;
    float NormalStrength = 2.0f;
    float InteractionHeightBand = 1.0f;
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
};

struct WaterRippleGpuBinding
{
    Rendering::RenderGraph::RGTexture Texture{};
    Rendering::TextureHandle Handle{};
    /// (minX, minZ, 1 / spanX, 1 / spanZ)
    Mathematics::Vector4 BoundsXZ{0.0f, 0.0f, 0.0f, 0.0f};
    /// (waterY, maxAmplitude, normalStrength, peakAmplitude)
    Mathematics::Vector4 WaterParams{0.0f, 0.25f, 2.0f, 0.0f};
    uint64_t Revision = 0u;
    bool UploadedThisFrame = false;
};

/// Per-world shallow-water pool ripple feature: manages WaterRippleSimulation instances keyed by
/// (worldId, poolEntityBits), steps active pools, skips quiescent pools, and uploads RGBA8_UNORM
/// normal+height textures lazily via RenderGraph.
class WaterRippleFeature final : public Engine::Renderer::IRenderFeature
{
public:
    ~WaterRippleFeature() override;

    void SyncPools(Engine::Renderer::RenderServices& services, uint64_t worldId,
                   std::span<const WaterRipplePoolSnapshot> pools,
                   std::span<const WaterRippleImpulse> impulses,
                   float deltaSeconds);
    void ClearWorld(uint64_t worldId);

    bool InjectSplash(uint64_t worldId, float worldX, float worldY, float worldZ,
                      float radiusMeters, float strength);
    float SampleHeightWorld(uint64_t worldId, uint64_t poolEntityBits, float worldX, float worldZ) const;
    uint64_t GetRevision(uint64_t worldId, uint64_t poolEntityBits) const;
    bool HasPool(uint64_t worldId, uint64_t poolEntityBits) const;

    bool DeclareUploadRG(Rendering::RenderGraph::RGFrame& frame, uint64_t worldId,
                         uint64_t poolEntityBits, WaterRippleGpuBinding& outBinding);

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
        uint64_t ConfigDigest = 0u;
        uint64_t Revision = 0u;
        uint64_t UploadedRevision = 0u;
        std::vector<uint8_t> PendingRgba;
        Rendering::TextureHandle GpuTexture{};
        uint32_t GpuWidth = 0u;
        uint32_t GpuHeight = 0u;
    };

    void ReleaseGpuTexture(PoolState& state);

    Engine::Renderer::RenderServices* m_Services = nullptr;
    mutable std::mutex m_Mutex;
    std::map<PoolKey, PoolState> m_Pools;
};

} // namespace GameEngine::Ocean
