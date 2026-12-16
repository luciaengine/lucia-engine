#include "Engine/Rendering/ContactShadowFeature.h"

#include "Engine/Rendering/RenderServices.h"
#include "Mathematics/Interpolation.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Types/FlatSet.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace GameEngine::Engine::Renderer
{
namespace
{
uint64_t HashContactShadowFloat(uint64_t h, float v)
{
    const float clean = (v == 0.0f) ? 0.0f : v;
    return Hashing::Fnv1a64(&clean, sizeof(clean), h);
}

uint64_t HashReceiver(const ContactShadowReceiverDesc& r)
{
    uint64_t h = Hashing::kFnv1a64OffsetBasis;
    h = HashContactShadowFloat(h, r.BoundsMinXZ.x);
    h = HashContactShadowFloat(h, r.BoundsMinXZ.y);
    h = HashContactShadowFloat(h, r.BoundsMaxXZ.x);
    h = HashContactShadowFloat(h, r.BoundsMaxXZ.y);
    h = HashContactShadowFloat(h, r.ReceiverY);
    h = HashContactShadowFloat(h, r.MaxCasterGapY);
    h = HashContactShadowFloat(h, r.TexelsPerMeter);
    return h;
}

uint64_t HashFootprints(uint64_t seed, std::span<const ContactShadowFootprint> footprints)
{
    uint64_t h = seed;
    const uint64_t count = footprints.size();
    h = Hashing::Fnv1a64(&count, sizeof(count), h);
    for (const auto& fp : footprints)
    {
        h = HashContactShadowFloat(h, fp.Center.x);
        h = HashContactShadowFloat(h, fp.Center.y);
        h = HashContactShadowFloat(h, fp.Center.z);
        h = HashContactShadowFloat(h, fp.HalfExtents.x);
        h = HashContactShadowFloat(h, fp.HalfExtents.y);
        h = HashContactShadowFloat(h, fp.YawRadians);
        h = HashContactShadowFloat(h, fp.Height);
        h = HashContactShadowFloat(h, fp.Opacity);
        h = HashContactShadowFloat(h, fp.Softness);
    }
    return h;
}
} // namespace

void ContactShadowFeature::SyncWorld(RenderServices& services, uint64_t worldId,
                                     const ContactShadowWorldSnapshot& snapshot)
{
    std::lock_guard lock(m_Mutex);
    m_Services = &services;

    std::vector<ContactShadowReceiverEntry> entries = snapshot.Receivers;
    if (entries.empty() && snapshot.HasReceiver)
    {
        ContactShadowReceiverEntry single{};
        single.EntityBits = 0u;
        single.Receiver = snapshot.Receiver;
        single.Strength = snapshot.Strength;
        single.HeightTolerance = snapshot.HeightTolerance;
        single.EdgeFadeUV = snapshot.EdgeFadeUV;
        entries.push_back(single);
    }

    if (entries.empty())
    {
        m_Worlds.Erase(worldId);
        return;
    }

    if (entries.size() > kMaxReceiversPerWorld)
        entries.resize(kMaxReceiversPerWorld);

    auto& worldState = m_Worlds.GetOrInsert(worldId);
    FlatSet<uint64_t> aliveIds;
    aliveIds.Reserve(entries.size());
    for (const auto& entry : entries)
        aliveIds.Insert(entry.EntityBits);

    worldState.Receivers.EraseIf([&aliveIds](uint64_t entityBits, const ReceiverState&) {
        return !aliveIds.Contains(entityBits);
    });

    const uint64_t dynamicDigest = HashFootprints(Hashing::kFnv1a64OffsetBasis, snapshot.DynamicCasters);
    const bool hasDynamic = !snapshot.DynamicCasters.empty();

    for (const auto& entry : entries)
    {
        auto& state = worldState.Receivers.GetOrInsert(entry.EntityBits);
        state.EntityBits = entry.EntityBits;
        if (state.PoolName.empty())
            state.PoolName = "ContactShadow.W" + std::to_string(worldId) + ".E" + std::to_string(entry.EntityBits);
        state.Strength = Math::Clamp01(std::isfinite(entry.Strength) ? entry.Strength : 1.0f);
        state.HeightTolerance = std::isfinite(entry.HeightTolerance) ? std::max(0.02f, entry.HeightTolerance) : 0.25f;
        state.EdgeFadeUV = std::isfinite(entry.EdgeFadeUV) ? std::clamp(entry.EdgeFadeUV, 0.001f, 0.5f) : 0.05f;

        const uint64_t receiverDigest = HashReceiver(entry.Receiver);
        const uint64_t staticDigest = HashFootprints(receiverDigest, snapshot.StaticCasters);

        bool changed = false;
        if (!state.HasBakedStatic || state.StaticDigest != staticDigest)
        {
            if (!state.Map.Configure(entry.Receiver))
            {
                worldState.Receivers.Erase(entry.EntityBits);
                continue;
            }
            state.Map.SetStaticFootprints(snapshot.StaticCasters);
            state.StaticDigest = staticDigest;
            state.HasBakedStatic = true;
            ++state.StaticBakeCount;
            changed = true;
        }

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

    if (worldState.Receivers.Empty())
        m_Worlds.Erase(worldId);
}

void ContactShadowFeature::ClearWorld(uint64_t worldId)
{
    std::lock_guard lock(m_Mutex);
    m_Worlds.Erase(worldId);
}

bool ContactShadowFeature::HasReceiver(uint64_t worldId) const
{
    return GetReceiverCount(worldId) > 0u;
}

uint32_t ContactShadowFeature::GetReceiverCount(uint64_t worldId) const
{
    std::lock_guard lock(m_Mutex);
    const auto* worldState = m_Worlds.Find(worldId);
    if (!worldState)
        return 0u;
    uint32_t count = 0u;
    for (const auto& [id, state] : worldState->Receivers)
    {
        if (state.Map.IsConfigured())
            ++count;
    }
    return count;
}

float ContactShadowFeature::SampleWorld(uint64_t worldId, float worldX, float worldZ) const
{
    std::lock_guard lock(m_Mutex);
    const auto* worldState = m_Worlds.Find(worldId);
    if (!worldState)
        return 1.0f;
    float minVis = 1.0f;
    for (const auto& [id, state] : worldState->Receivers)
    {
        if (state.Map.IsConfigured())
            minVis = std::min(minVis, state.Map.SampleWorld(worldX, worldZ));
    }
    return minVis;
}

uint64_t ContactShadowFeature::GetRevision(uint64_t worldId) const
{
    std::lock_guard lock(m_Mutex);
    const auto* worldState = m_Worlds.Find(worldId);
    if (!worldState || worldState->Receivers.Empty())
        return 0u;
    uint64_t total = 0u;
    for (const auto& [id, state] : worldState->Receivers)
        total += state.Revision;
    return total;
}

uint64_t ContactShadowFeature::GetStaticBakeCount(uint64_t worldId) const
{
    std::lock_guard lock(m_Mutex);
    const auto* worldState = m_Worlds.Find(worldId);
    if (!worldState || worldState->Receivers.Empty())
        return 0u;
    return worldState->Receivers.begin()->second.StaticBakeCount;
}

bool ContactShadowFeature::DeclareReceiverUploadRG(Rendering::RenderGraph::RGFrame& frame, Rendering::IDevice& device,
                                                   ReceiverState& state, ContactShadowGpuBinding& outBinding)
{
    outBinding = {};
    if (!state.Map.IsConfigured())
        return false;

    const uint32_t w = state.Map.Width();
    const uint32_t h = state.Map.Height();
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
    desc.debugName = state.PoolName.c_str();

    outBinding.Texture = frame.ImportPersistentTexture(state.PoolName.c_str(), desc);
    if (!outBinding.Texture.IsValid())
        return false;
    const Rendering::TextureHandle physical = frame.PhysicalTexture(outBinding.Texture);
    if (!physical.IsValid())
        return false;

    const auto& receiver = state.Map.Desc();
    const float spanX = std::max(1e-4f, receiver.BoundsMaxXZ.x - receiver.BoundsMinXZ.x);
    const float spanZ = std::max(1e-4f, receiver.BoundsMaxXZ.y - receiver.BoundsMinXZ.y);
    outBinding.Handle = physical;
    outBinding.BoundsXZ = {receiver.BoundsMinXZ.x, receiver.BoundsMinXZ.y, 1.0f / spanX, 1.0f / spanZ};
    outBinding.ReceiverParams = {receiver.ReceiverY, state.HeightTolerance, state.EdgeFadeUV, state.Strength};
    outBinding.Revision = state.Revision;

    const bool handleChanged = physical != state.LastPhysicalHandle;
    const bool needsUpload =
        (handleChanged || state.UploadedRevision != state.Revision) && state.PendingBytes.size() == size_t(w) * h;

    if (needsUpload)
    {
        const size_t rowAlign = std::max<size_t>(1u, device.GetCapabilities().textureCopyRowPitchAlignment);
        const size_t rowPitch = ((size_t(w) + rowAlign - 1u) / rowAlign) * rowAlign;
        const size_t totalBytes = rowPitch * size_t(h);
        const auto staging = frame.AllocUpload(totalBytes, std::max<uint64_t>(rowAlign, 16u));
        if (staging.Valid())
        {
            auto* dst = static_cast<uint8_t*>(staging.Ptr);
            for (uint32_t y = 0; y < h; ++y)
                std::memcpy(dst + size_t(y) * rowPitch, state.PendingBytes.data() + size_t(y) * w, w);
            const auto rgTex = outBinding.Texture;
            const std::string passName = state.PoolName + ".Upload";
            frame.AddPass(
                passName.c_str(), Rendering::PassPhase::kDefault,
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
            state.LastPhysicalHandle = physical;
            state.UploadedRevision = state.Revision;
            outBinding.UploadedThisFrame = true;
        }
    }
    return true;
}

bool ContactShadowFeature::DeclareUploadRG(Rendering::RenderGraph::RGFrame& frame, uint64_t worldId,
                                           ContactShadowGpuBinding& outBinding)
{
    outBinding = {};
    std::lock_guard lock(m_Mutex);
    auto* worldState = m_Worlds.Find(worldId);
    if (!worldState || worldState->Receivers.Empty() || !m_Services)
        return false;
    auto* device = m_Services->GetDevice();
    if (!device)
        return false;
    return DeclareReceiverUploadRG(frame, *device, worldState->Receivers.begin()->second, outBinding);
}

bool ContactShadowFeature::DeclareAllUploadsRG(Rendering::RenderGraph::RGFrame& frame, uint64_t worldId,
                                               std::vector<ContactShadowGpuBinding>& outBindings)
{
    outBindings.clear();
    std::lock_guard lock(m_Mutex);
    auto* worldState = m_Worlds.Find(worldId);
    if (!worldState || worldState->Receivers.Empty() || !m_Services)
        return false;
    auto* device = m_Services->GetDevice();
    if (!device)
        return false;

    outBindings.reserve(worldState->Receivers.Size());
    for (auto& [id, state] : worldState->Receivers)
    {
        ContactShadowGpuBinding binding{};
        if (DeclareReceiverUploadRG(frame, *device, state, binding))
            outBindings.push_back(binding);
    }
    return !outBindings.empty();
}

} // namespace GameEngine::Engine::Renderer
