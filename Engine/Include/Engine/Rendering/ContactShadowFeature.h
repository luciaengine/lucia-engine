#pragma once

#include "Engine/Rendering/ContactShadowMap.h"
#include "Engine/Rendering/IRenderFeature.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Core/Handle.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"

#include <cstdint>
#include <map>
#include <mutex>
#include <vector>

namespace GameEngine::Engine::Renderer
{

class RenderServices;

struct ContactShadowWorldSnapshot
{
    bool HasReceiver = false;
    ContactShadowReceiverDesc Receiver{};
    float Strength = 1.0f;
    float HeightTolerance = 0.25f;
    float EdgeFadeUV = 0.05f;
    std::vector<ContactShadowFootprint> StaticCasters;
    std::vector<ContactShadowFootprint> DynamicCasters;
};

/// Ready-to-bind GPU texture and shader parameters matching GE_SampleContactShadow in contact_shadow_sample.glsl.
struct ContactShadowGpuBinding
{
    Rendering::RenderGraph::RGTexture Texture{};
    Rendering::TextureHandle Handle{};
    /// (minX, minZ, 1 / spanX, 1 / spanZ)
    Mathematics::Vector4 BoundsXZ{0.0f, 0.0f, 0.0f, 0.0f};
    /// (receiverY, heightTolerance, edgeFadeUV, strength)
    Mathematics::Vector4 ReceiverParams{0.0f, 0.25f, 0.05f, 0.0f};
    uint64_t Revision = 0u;
    bool UploadedThisFrame = false;
};

/// Per-world GPU contact-shadow feature: caches static footprint rasterization across frames,
/// composites dynamic footprints only on change, and uploads R8_UNORM visibility via RenderGraph.
class ContactShadowFeature final : public IRenderFeature
{
public:
    ~ContactShadowFeature() override;

    void SyncWorld(RenderServices& services, uint64_t worldId, const ContactShadowWorldSnapshot& snapshot);
    void ClearWorld(uint64_t worldId);
    bool HasReceiver(uint64_t worldId) const;
    float SampleWorld(uint64_t worldId, float worldX, float worldZ) const;
    uint64_t GetRevision(uint64_t worldId) const;
    uint64_t GetStaticBakeCount(uint64_t worldId) const;

    /// Imports the world's persistent R8_UNORM contact-shadow texture into `frame`, scheduling a
    /// staging copy pass only when CPU revision advanced ahead of the GPU copy.
    bool DeclareUploadRG(Rendering::RenderGraph::RGFrame& frame, uint64_t worldId,
                         ContactShadowGpuBinding& outBinding);

private:
    struct WorldState
    {
        ContactShadowMap Map;
        float Strength = 1.0f;
        float HeightTolerance = 0.25f;
        float EdgeFadeUV = 0.05f;
        uint64_t StaticDigest = 0u;
        uint64_t DynamicDigest = 0u;
        bool HasBakedStatic = false;
        bool HasDynamic = false;
        uint64_t StaticBakeCount = 0u;
        uint64_t Revision = 0u;
        uint64_t UploadedRevision = 0u;
        std::vector<uint8_t> PendingBytes;
        Rendering::TextureHandle GpuTexture{};
        uint32_t GpuWidth = 0u;
        uint32_t GpuHeight = 0u;
    };

    void ReleaseGpuTexture(WorldState& state);

    RenderServices* m_Services = nullptr;
    mutable std::mutex m_Mutex;
    std::map<uint64_t, WorldState> m_Worlds;
};

} // namespace GameEngine::Engine::Renderer
