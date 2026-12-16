#include "Ocean/WaterRippleFeature.h"

#include "Engine/Rendering/RenderServices.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>

namespace GameEngine::Ocean
{
namespace
{
uint64_t MixBytes(uint64_t h, const void* data, size_t size)
{
    const auto* bytes = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < size; ++i)
    {
        h ^= bytes[i];
        h *= 1099511628211ull;
    }
    return h;
}

uint64_t MixFloat(uint64_t h, float v)
{
    const float clean = (v == 0.0f) ? 0.0f : v;
    return MixBytes(h, &clean, sizeof(clean));
}

uint64_t HashPoolDesc(const WaterRipplePoolDesc& desc)
{
    uint64_t h = 14695981039346656037ull;
    h = MixFloat(h, desc.BoundsMinXZ.x);
    h = MixFloat(h, desc.BoundsMinXZ.y);
    h = MixFloat(h, desc.BoundsMaxXZ.x);
    h = MixFloat(h, desc.BoundsMaxXZ.y);
    h = MixBytes(h, &desc.Width, sizeof(desc.Width));
    h = MixBytes(h, &desc.Height, sizeof(desc.Height));
    h = MixFloat(h, desc.WaveSpeed);
    h = MixFloat(h, desc.Damping);
    h = MixFloat(h, desc.MaxAmplitude);
    return h;
}
} // namespace

WaterRippleFeature::~WaterRippleFeature()
{
    std::lock_guard lock(m_Mutex);
    for (auto& [key, state] : m_Pools)
        ReleaseGpuTexture(state);
    m_Pools.clear();
}

void WaterRippleFeature::ReleaseGpuTexture(PoolState& state)
{
    if (m_Services && state.GpuTexture.IsValid())
    {
        if (auto* device = m_Services->GetDevice())
            device->DestroyTexture(state.GpuTexture);
    }
    state.GpuTexture = {};
    state.GpuWidth = 0u;
    state.GpuHeight = 0u;
    state.UploadedRevision = 0u;
}

void WaterRippleFeature::SyncPools(Engine::Renderer::RenderServices& services, uint64_t worldId,
                                   std::span<const WaterRipplePoolSnapshot> pools,
                                   std::span<const WaterRippleImpulse> impulses,
                                   float deltaSeconds)
{
    std::lock_guard lock(m_Mutex);
    m_Services = &services;

    std::set<uint64_t> aliveIds;
    for (const auto& snap : pools)
        aliveIds.insert(snap.EntityBits);

    for (auto it = m_Pools.begin(); it != m_Pools.end();)
    {
        if (it->first.WorldId == worldId && !aliveIds.contains(it->first.EntityBits))
        {
            ReleaseGpuTexture(it->second);
            it = m_Pools.erase(it);
        }
        else
        {
            ++it;
        }
    }

    for (const auto& snap : pools)
    {
        auto& state = m_Pools[{worldId, snap.EntityBits}];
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
    for (auto it = m_Pools.begin(); it != m_Pools.end();)
    {
        if (it->first.WorldId == worldId)
        {
            ReleaseGpuTexture(it->second);
            it = m_Pools.erase(it);
        }
        else
        {
            ++it;
        }
    }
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
    const auto it = m_Pools.find({worldId, poolEntityBits});
    if (it == m_Pools.end() || !it->second.Sim.IsConfigured())
        return 0.0f;
    return it->second.Sim.SampleHeightWorld(worldX, worldZ);
}

uint64_t WaterRippleFeature::GetRevision(uint64_t worldId, uint64_t poolEntityBits) const
{
    std::lock_guard lock(m_Mutex);
    const auto it = m_Pools.find({worldId, poolEntityBits});
    return it == m_Pools.end() ? 0u : it->second.Revision;
}

bool WaterRippleFeature::HasPool(uint64_t worldId, uint64_t poolEntityBits) const
{
    std::lock_guard lock(m_Mutex);
    const auto it = m_Pools.find({worldId, poolEntityBits});
    return it != m_Pools.end() && it->second.Sim.IsConfigured();
}

bool WaterRippleFeature::DeclareUploadRG(Rendering::RenderGraph::RGFrame& frame, uint64_t worldId,
                                         uint64_t poolEntityBits, WaterRippleGpuBinding& outBinding)
{
    outBinding = {};
    std::lock_guard lock(m_Mutex);
    const auto it = m_Pools.find({worldId, poolEntityBits});
    if (it == m_Pools.end() || !it->second.Sim.IsConfigured() || !m_Services)
        return false;

    auto* device = m_Services->GetDevice();
    if (!device)
        return false;

    auto& state = it->second;
    const uint32_t w = state.Sim.Width();
    const uint32_t h = state.Sim.Height();
    if (!state.GpuTexture.IsValid() || state.GpuWidth != w || state.GpuHeight != h)
    {
        ReleaseGpuTexture(state);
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
        desc.initialState = Rendering::ResourceState::ShaderResource;
        desc.debugName = "WaterRippleNormalHeight";
        state.GpuTexture = device->CreateTexture(desc);
        if (!state.GpuTexture.IsValid())
            return false;
        state.GpuWidth = w;
        state.GpuHeight = h;
        state.UploadedRevision = 0u;
    }

    const auto& d = state.Sim.Desc();
    const float spanX = std::max(1e-4f, d.BoundsMaxXZ.x - d.BoundsMinXZ.x);
    const float spanZ = std::max(1e-4f, d.BoundsMaxXZ.y - d.BoundsMinXZ.y);
    outBinding.Handle = state.GpuTexture;
    outBinding.BoundsXZ = {d.BoundsMinXZ.x, d.BoundsMinXZ.y, 1.0f / spanX, 1.0f / spanZ};
    outBinding.WaterParams = {state.WaterY, d.MaxAmplitude, state.NormalStrength, state.Sim.PeakAmplitude()};
    outBinding.Revision = state.Revision;

    const size_t expectedBytes = size_t(w) * size_t(h) * 4u;
    const bool needsUpload = state.UploadedRevision != state.Revision && state.PendingRgba.size() == expectedBytes;
    const Rendering::ResourceState importState =
        needsUpload ? Rendering::ResourceState::Undefined : Rendering::ResourceState::ShaderResource;
    outBinding.Texture = frame.ImportExternalTexture("WaterRipple.NormalHeight", state.GpuTexture, importState,
                                                     Rendering::TextureFormat::RGBA8_UNORM);
    if (!outBinding.Texture.IsValid())
        return false;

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
                std::memcpy(dst + size_t(y) * rowPitch, state.PendingRgba.data() + size_t(y) * srcRowBytes, srcRowBytes);
            const auto rgTex = outBinding.Texture;
            const auto texHandle = state.GpuTexture;
            frame.AddPass(
                "WaterRipple.Upload", Rendering::PassPhase::kDefault,
                [rgTex](Rendering::RenderGraph::RGPassBuilder& p) {
                    p.Write(rgTex, Rendering::RenderGraph::RGTextureWrite::CopyDst);
                },
                [staging, texHandle, w, h, rowPitch](Rendering::RenderGraph::RGContext& ctx) {
                    if (!ctx.Cmd)
                        return;
                    ctx.Cmd->CopyBufferToTextureSubresource(staging.Buffer, texHandle, 0u, 0u, w, h,
                                                            staging.Offset, rowPitch, 1u, 0u, 0u, 0u,
                                                            Rendering::ResourceState::CopyDest);
                });
            state.UploadedRevision = state.Revision;
            outBinding.UploadedThisFrame = true;
        }
    }
    return true;
}

} // namespace GameEngine::Ocean
