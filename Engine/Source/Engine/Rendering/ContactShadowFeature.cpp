#include "Engine/Rendering/ContactShadowFeature.h"

#include "Engine/Rendering/RenderServices.h"
#include "Mathematics/Interpolation.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace GameEngine::Engine::Renderer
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

uint64_t HashReceiver(const ContactShadowReceiverDesc& r)
{
    uint64_t h = 14695981039346656037ull;
    h = MixFloat(h, r.BoundsMinXZ.x);
    h = MixFloat(h, r.BoundsMinXZ.y);
    h = MixFloat(h, r.BoundsMaxXZ.x);
    h = MixFloat(h, r.BoundsMaxXZ.y);
    h = MixFloat(h, r.ReceiverY);
    h = MixFloat(h, r.MaxCasterGapY);
    h = MixFloat(h, r.TexelsPerMeter);
    return h;
}

uint64_t HashFootprints(uint64_t seed, std::span<const ContactShadowFootprint> footprints)
{
    uint64_t h = seed;
    const uint64_t count = footprints.size();
    h = MixBytes(h, &count, sizeof(count));
    for (const auto& fp : footprints)
    {
        h = MixFloat(h, fp.Center.x);
        h = MixFloat(h, fp.Center.y);
        h = MixFloat(h, fp.Center.z);
        h = MixFloat(h, fp.HalfExtents.x);
        h = MixFloat(h, fp.HalfExtents.y);
        h = MixFloat(h, fp.YawRadians);
        h = MixFloat(h, fp.Height);
        h = MixFloat(h, fp.Opacity);
        h = MixFloat(h, fp.Softness);
    }
    return h;
}
} // namespace

ContactShadowFeature::~ContactShadowFeature()
{
    std::lock_guard lock(m_Mutex);
    for (auto& [worldId, state] : m_Worlds)
        ReleaseGpuTexture(state);
    m_Worlds.clear();
}

void ContactShadowFeature::ReleaseGpuTexture(WorldState& state)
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

void ContactShadowFeature::SyncWorld(RenderServices& services, uint64_t worldId,
                                     const ContactShadowWorldSnapshot& snapshot)
{
    std::lock_guard lock(m_Mutex);
    m_Services = &services;
    if (!snapshot.HasReceiver)
    {
        if (auto it = m_Worlds.find(worldId); it != m_Worlds.end())
        {
            ReleaseGpuTexture(it->second);
            m_Worlds.erase(it);
        }
        return;
    }

    auto& state = m_Worlds[worldId];
    state.Strength = Math::Clamp01(std::isfinite(snapshot.Strength) ? snapshot.Strength : 1.0f);
    state.HeightTolerance = std::isfinite(snapshot.HeightTolerance) ? std::max(0.02f, snapshot.HeightTolerance) : 0.25f;
    state.EdgeFadeUV = std::isfinite(snapshot.EdgeFadeUV) ? std::clamp(snapshot.EdgeFadeUV, 0.001f, 0.5f) : 0.05f;

    const uint64_t receiverDigest = HashReceiver(snapshot.Receiver);
    const uint64_t staticDigest = HashFootprints(receiverDigest, snapshot.StaticCasters);
    const uint64_t dynamicDigest = HashFootprints(14695981039346656037ull, snapshot.DynamicCasters);

    bool changed = false;
    if (!state.HasBakedStatic || state.StaticDigest != staticDigest)
    {
        if (!state.Map.Configure(snapshot.Receiver))
        {
            ReleaseGpuTexture(state);
            m_Worlds.erase(worldId);
            return;
        }
        state.Map.SetStaticFootprints(snapshot.StaticCasters);
        state.StaticDigest = staticDigest;
        state.HasBakedStatic = true;
        ++state.StaticBakeCount;
        changed = true;
    }

    const bool hasDynamic = !snapshot.DynamicCasters.empty();
    if (changed || hasDynamic != state.HasDynamic || (hasDynamic && state.DynamicDigest != dynamicDigest))
    {
        state.Map.CompositeDynamicFootprints(snapshot.DynamicCasters);
        state.DynamicDigest = dynamicDigest;
        state.HasDynamic = hasDynamic;
        changed = true;
    }

    if (changed)
    {
        state.Map.ExportR8Unorm(state.PendingBytes);
        ++state.Revision;
    }
}

void ContactShadowFeature::ClearWorld(uint64_t worldId)
{
    std::lock_guard lock(m_Mutex);
    if (auto it = m_Worlds.find(worldId); it != m_Worlds.end())
    {
        ReleaseGpuTexture(it->second);
        m_Worlds.erase(it);
    }
}

bool ContactShadowFeature::HasReceiver(uint64_t worldId) const
{
    std::lock_guard lock(m_Mutex);
    const auto it = m_Worlds.find(worldId);
    return it != m_Worlds.end() && it->second.Map.IsConfigured();
}

float ContactShadowFeature::SampleWorld(uint64_t worldId, float worldX, float worldZ) const
{
    std::lock_guard lock(m_Mutex);
    const auto it = m_Worlds.find(worldId);
    if (it == m_Worlds.end())
        return 1.0f;
    return it->second.Map.SampleWorld(worldX, worldZ);
}

uint64_t ContactShadowFeature::GetRevision(uint64_t worldId) const
{
    std::lock_guard lock(m_Mutex);
    const auto it = m_Worlds.find(worldId);
    return it == m_Worlds.end() ? 0u : it->second.Revision;
}

uint64_t ContactShadowFeature::GetStaticBakeCount(uint64_t worldId) const
{
    std::lock_guard lock(m_Mutex);
    const auto it = m_Worlds.find(worldId);
    return it == m_Worlds.end() ? 0u : it->second.StaticBakeCount;
}

bool ContactShadowFeature::DeclareUploadRG(Rendering::RenderGraph::RGFrame& frame, uint64_t worldId,
                                           ContactShadowGpuBinding& outBinding)
{
    outBinding = {};
    std::lock_guard lock(m_Mutex);
    const auto it = m_Worlds.find(worldId);
    if (it == m_Worlds.end() || !it->second.Map.IsConfigured() || !m_Services)
        return false;

    auto* device = m_Services->GetDevice();
    if (!device)
        return false;

    auto& state = it->second;
    const uint32_t w = state.Map.Width();
    const uint32_t h = state.Map.Height();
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
        desc.format = static_cast<uint32_t>(Rendering::TextureFormat::R8_UNORM);
        desc.usage = static_cast<uint32_t>(Rendering::TextureUsage::TransferDst |
                                           Rendering::TextureUsage::ShaderResource);
        desc.persistent = true;
        desc.initialState = Rendering::ResourceState::ShaderResource;
        desc.debugName = "ContactShadowMap";
        state.GpuTexture = device->CreateTexture(desc);
        if (!state.GpuTexture.IsValid())
            return false;
        state.GpuWidth = w;
        state.GpuHeight = h;
        state.UploadedRevision = 0u;
    }

    const auto& receiver = state.Map.Desc();
    const float spanX = std::max(1e-4f, receiver.BoundsMaxXZ.x - receiver.BoundsMinXZ.x);
    const float spanZ = std::max(1e-4f, receiver.BoundsMaxXZ.y - receiver.BoundsMinXZ.y);
    outBinding.Handle = state.GpuTexture;
    outBinding.BoundsXZ = {receiver.BoundsMinXZ.x, receiver.BoundsMinXZ.y, 1.0f / spanX, 1.0f / spanZ};
    outBinding.ReceiverParams = {receiver.ReceiverY, state.HeightTolerance, state.EdgeFadeUV, state.Strength};
    outBinding.Revision = state.Revision;

    const bool needsUpload = state.UploadedRevision != state.Revision && state.PendingBytes.size() == size_t(w) * h;
    const Rendering::ResourceState importState =
        needsUpload ? Rendering::ResourceState::Undefined : Rendering::ResourceState::ShaderResource;
    outBinding.Texture = frame.ImportExternalTexture("ContactShadow.Map", state.GpuTexture, importState,
                                                     Rendering::TextureFormat::R8_UNORM);
    if (!outBinding.Texture.IsValid())
        return false;

    if (needsUpload)
    {
        const size_t rowAlign = std::max<size_t>(1u, device->GetCapabilities().textureCopyRowPitchAlignment);
        const size_t rowPitch = ((size_t(w) + rowAlign - 1u) / rowAlign) * rowAlign;
        const size_t totalBytes = rowPitch * size_t(h);
        const auto staging = frame.AllocUpload(totalBytes, std::max<uint64_t>(rowAlign, 16u));
        if (staging.Valid())
        {
            auto* dst = static_cast<uint8_t*>(staging.Ptr);
            for (uint32_t y = 0; y < h; ++y)
                std::memcpy(dst + size_t(y) * rowPitch, state.PendingBytes.data() + size_t(y) * w, w);
            const auto rgTex = outBinding.Texture;
            const auto texHandle = state.GpuTexture;
            frame.AddPass(
                "ContactShadow.Upload", Rendering::PassPhase::kDefault,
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

} // namespace GameEngine::Engine::Renderer
