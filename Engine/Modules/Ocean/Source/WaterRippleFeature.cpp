#include "Ocean/WaterRippleFeature.h"

#include "Engine/Rendering/RenderServices.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Types/FlatSet.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace GameEngine::Ocean
{
namespace
{
uint64_t HashRippleFloat(uint64_t h, float v)
{
    const float clean = (v == 0.0f) ? 0.0f : v;
    return Hashing::Fnv1a64(&clean, sizeof(clean), h);
}

uint64_t HashPoolDesc(const WaterRipplePoolDesc& desc)
{
    uint64_t h = Hashing::kFnv1a64OffsetBasis;
    h = HashRippleFloat(h, desc.BoundsMinXZ.x);
    h = HashRippleFloat(h, desc.BoundsMinXZ.y);
    h = HashRippleFloat(h, desc.BoundsMaxXZ.x);
    h = HashRippleFloat(h, desc.BoundsMaxXZ.y);
    h = Hashing::Fnv1a64(&desc.Width, sizeof(desc.Width), h);
    h = Hashing::Fnv1a64(&desc.Height, sizeof(desc.Height), h);
    h = HashRippleFloat(h, desc.WaveSpeed);
    h = HashRippleFloat(h, desc.Damping);
    h = HashRippleFloat(h, desc.MaxAmplitude);
    return h;
}
} // namespace

void WaterRippleFeature::SyncPools(Engine::Renderer::RenderServices& services, uint64_t worldId,
                                   std::span<const WaterRipplePoolSnapshot> pools,
                                   std::span<const WaterRippleImpulse> impulses,
                                   float deltaSeconds)
{
    std::lock_guard lock(m_Mutex);
    m_Services = &services;

    FlatSet<uint64_t> aliveIds;
    aliveIds.Reserve(pools.size());
    for (const auto& snap : pools)
        aliveIds.Insert(snap.EntityBits);

    m_Pools.EraseIf([worldId, &aliveIds](const PoolKey& key, const PoolState&) {
        return key.WorldId == worldId && !aliveIds.Contains(key.EntityBits);
    });

    for (const auto& snap : pools)
    {
        auto& state = m_Pools.GetOrInsert({worldId, snap.EntityBits});
        if (state.PoolName.empty())
            state.PoolName = "WaterRipple.W" + std::to_string(worldId) + ".E" + std::to_string(snap.EntityBits);
        state.WaterY = snap.WaterY;
        state.NormalStrength = std::isfinite(snap.NormalStrength) ? std::max(0.0f, snap.NormalStrength) : 2.0f;
        state.InteractionHeightBand =
            std::isfinite(snap.InteractionHeightBand) ? std::max(0.05f, snap.InteractionHeightBand) : 1.0f;

        const uint64_t digest = HashPoolDesc(snap.Desc);
        bool dirty = false;
        if (!state.Sim.IsConfigured() || state.ConfigDigest != digest)
        {
            if (!state.Sim.Configure(snap.Desc))
                continue;
            state.ConfigDigest = digest;
            dirty = true;
        }

        for (const auto& imp : impulses)
        {
            if (std::abs(imp.WorldY - state.WaterY) > state.InteractionHeightBand)
                continue;
            const bool hit = imp.IsTrail
                ? state.Sim.AddFootstepTrail(imp.FromX, imp.FromZ, imp.ToX, imp.ToZ, imp.RadiusMeters, imp.Strength)
                : state.Sim.AddSplashWorld(imp.ToX, imp.ToZ, imp.RadiusMeters, imp.Strength);
            dirty = dirty || hit;
        }

        const uint32_t stepped = state.Sim.Step(deltaSeconds);
        if (dirty || stepped > 0u)
        {
            state.Sim.BakeNormalHeightRGBA8(state.PendingRgba, state.NormalStrength);
            ++state.Revision;
        }
    }
}

void WaterRippleFeature::ClearWorld(uint64_t worldId)
{
    std::lock_guard lock(m_Mutex);
    m_Pools.EraseIf([worldId](const PoolKey& key, const PoolState&) { return key.WorldId == worldId; });
}

bool WaterRippleFeature::InjectSplash(uint64_t worldId, float worldX, float worldY, float worldZ,
                                      float radiusMeters, float strength)
{
    std::lock_guard lock(m_Mutex);
    bool any = false;
    for (auto& [key, state] : m_Pools)
    {
        if (key.WorldId != worldId || !state.Sim.IsConfigured())
            continue;
        if (std::abs(worldY - state.WaterY) > state.InteractionHeightBand)
            continue;
        if (state.Sim.AddSplashWorld(worldX, worldZ, radiusMeters, strength))
        {
            state.Sim.BakeNormalHeightRGBA8(state.PendingRgba, state.NormalStrength);
            ++state.Revision;
            any = true;
        }
    }
    return any;
}

float WaterRippleFeature::SampleHeightWorld(uint64_t worldId, uint64_t poolEntityBits,
                                            float worldX, float worldZ) const
{
    std::lock_guard lock(m_Mutex);
    const auto* state = m_Pools.Find({worldId, poolEntityBits});
    if (!state || !state->Sim.IsConfigured())
        return 0.0f;
    return state->Sim.SampleHeightWorld(worldX, worldZ);
}

uint64_t WaterRippleFeature::GetRevision(uint64_t worldId, uint64_t poolEntityBits) const
{
    std::lock_guard lock(m_Mutex);
    const auto* state = m_Pools.Find({worldId, poolEntityBits});
    return state ? state->Revision : 0u;
}

bool WaterRippleFeature::HasPool(uint64_t worldId, uint64_t poolEntityBits) const
{
    std::lock_guard lock(m_Mutex);
    const auto* state = m_Pools.Find({worldId, poolEntityBits});
    return state != nullptr && state->Sim.IsConfigured();
}

bool WaterRippleFeature::DeclareUploadRG(Rendering::RenderGraph::RGFrame& frame, uint64_t worldId,
                                         uint64_t poolEntityBits, WaterRippleGpuBinding& outBinding)
{
    outBinding = {};
    std::lock_guard lock(m_Mutex);
    auto* state = m_Pools.Find({worldId, poolEntityBits});
    if (!state || !state->Sim.IsConfigured() || !m_Services)
        return false;

    auto* device = m_Services->GetDevice();
    if (!device)
        return false;

    const uint32_t w = state->Sim.Width();
    const uint32_t h = state->Sim.Height();
    Rendering::TextureDesc desc{};
    desc.width = w;
    desc.height = h;
    desc.depth = 1u;
    desc.mipLevels = 1u;
    desc.arrayLayers = 1u;
    desc.sampleCount = 1u;
    desc.format = static_cast<uint32_t>(Rendering::TextureFormat::RGBA8_UNORM);
    desc.usage = static_cast<uint32_t>(Rendering::TextureUsage::TransferDst |
                                       Rendering::TextureUsage::ShaderResource);
    desc.persistent = true;
    desc.debugName = state->PoolName.c_str();

    outBinding.Texture = frame.ImportPersistentTexture(state->PoolName.c_str(), desc);
    if (!outBinding.Texture.IsValid())
        return false;
    const Rendering::TextureHandle physical = frame.PhysicalTexture(outBinding.Texture);
    if (!physical.IsValid())
        return false;

    const auto& d = state->Sim.Desc();
    const float spanX = std::max(1e-4f, d.BoundsMaxXZ.x - d.BoundsMinXZ.x);
    const float spanZ = std::max(1e-4f, d.BoundsMaxXZ.y - d.BoundsMinXZ.y);
    outBinding.Handle = physical;
    outBinding.BoundsXZ = {d.BoundsMinXZ.x, d.BoundsMinXZ.y, 1.0f / spanX, 1.0f / spanZ};
    outBinding.WaterParams = {state->WaterY, d.MaxAmplitude, state->NormalStrength, state->Sim.PeakAmplitude()};
    outBinding.Revision = state->Revision;

    const size_t expectedBytes = size_t(w) * size_t(h) * 4u;
    const bool handleChanged = physical != state->LastPhysicalHandle;
    const bool needsUpload =
        (handleChanged || state->UploadedRevision != state->Revision) && state->PendingRgba.size() == expectedBytes;

    if (needsUpload)
    {
        const size_t srcRowBytes = size_t(w) * 4u;
        const size_t rowAlign = std::max<size_t>(4u, device->GetCapabilities().textureCopyRowPitchAlignment);
        const size_t rowPitch = ((srcRowBytes + rowAlign - 1u) / rowAlign) * rowAlign;
        const size_t totalBytes = rowPitch * size_t(h);
        const auto staging = frame.AllocUpload(totalBytes, std::max<uint64_t>(rowAlign, 16u));
        if (staging.Valid())
        {
            auto* dst = static_cast<uint8_t*>(staging.Ptr);
            for (uint32_t y = 0; y < h; ++y)
                std::memcpy(dst + size_t(y) * rowPitch, state->PendingRgba.data() + size_t(y) * srcRowBytes, srcRowBytes);
            const auto rgTex = outBinding.Texture;
            frame.AddPass(
                "WaterRipple.Upload", Rendering::PassPhase::kDefault,
                [rgTex](Rendering::RenderGraph::RGPassBuilder& p) {
                    p.Write(rgTex, Rendering::RenderGraph::RGTextureWrite::CopyDst);
                },
                [staging, rgTex, w, h, rowPitch](Rendering::RenderGraph::RGContext& ctx) {
                    if (!ctx.Cmd)
                        return;
                    const auto tex = ctx.GetTexture(rgTex);
                    if (!tex.IsValid())
                        return;
                    ctx.Cmd->CopyBufferToTextureSubresource(staging.Buffer, tex, 0u, 0u, w, h,
                                                            staging.Offset, rowPitch, 1u, 0u, 0u, 0u,
                                                            Rendering::ResourceState::CopyDest);
                });
            frame.MarkPersistentTextureInitialized(outBinding.Texture);
            state->LastPhysicalHandle = physical;
            state->UploadedRevision = state->Revision;
            outBinding.UploadedThisFrame = true;
        }
    }
    return true;
}

} // namespace GameEngine::Ocean
