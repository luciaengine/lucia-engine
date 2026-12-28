#include "Engine/Rendering/SnowFieldFeature.h"

// Adapted from dxu/wobble-fx (snow/docs/snow/tracks.mjs and snow/docs/powder/{billows,cloud,flow}.mjs,
// MIT License, Copyright (c) 2026 dxu). See THIRD_PARTY_NOTICES.md.

#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"
#include "Mathematics/Interpolation.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"

#include <algorithm>
#include <cstring>

namespace GameEngine::Engine::Renderer
{
namespace
{

uint8_t PackUnorm(float value)
{
    return static_cast<uint8_t>(std::lround(Math::Clamp01(value) * 255.0f));
}

// IEEE binary16 conversion preserves sub-millimeter snow height deltas in R16G16B16A16_FLOAT.
uint16_t FloatToHalf(float value)
{
    uint32_t bits = 0u;
    std::memcpy(&bits, &value, sizeof(bits));
    const uint32_t sign = (bits >> 16u) & 0x8000u;
    const int32_t exp = static_cast<int32_t>((bits >> 23u) & 0xFFu) - 127 + 15;
    const uint32_t mant = bits & 0x007FFFFFu;
    if (exp <= 0)
        return static_cast<uint16_t>(sign);
    if (exp >= 31)
        return static_cast<uint16_t>(sign | 0x7C00u);
    return static_cast<uint16_t>(sign | (static_cast<uint32_t>(exp) << 10u) | (mant >> 13u));
}

} // namespace

SnowTrackField& SnowFieldFeature::AcquireTrackField(uint64_t worldId)
{
    std::lock_guard lock(m_Mutex);
    return m_Worlds.GetOrInsert(worldId).TrackField;
}

const SnowTrackField* SnowFieldFeature::FindTrackField(uint64_t worldId) const
{
    std::lock_guard lock(m_Mutex);
    const WorldState* state = m_Worlds.Find(worldId);
    return state ? &state->TrackField : nullptr;
}

void SnowFieldFeature::ClearWorld(uint64_t worldId)
{
    std::lock_guard lock(m_Mutex);
    m_Worlds.Erase(worldId);
}

void SnowFieldFeature::SetTrunkHollows(uint64_t worldId, std::span<const Mathematics::Vector4> trunks)
{
    std::lock_guard lock(m_Mutex);
    WorldState& state = m_Worlds.GetOrInsert(worldId);
    const uint32_t count = static_cast<uint32_t>(std::min<size_t>(trunks.size(), kMaxSnowTrunkHollows));
    state.TrunkCount = count;
    for (uint32_t i = 0u; i < count; ++i)
        state.Trunks[i] = trunks[i];
    for (uint32_t i = count; i < kMaxSnowTrunkHollows; ++i)
        state.Trunks[i] = {};
}

std::vector<Mathematics::Vector4> SnowFieldFeature::GetTrunkHollows(uint64_t worldId) const
{
    std::lock_guard lock(m_Mutex);
    const WorldState* state = m_Worlds.Find(worldId);
    if (!state || state->TrunkCount == 0u)
        return {};
    return {state->Trunks.begin(), state->Trunks.begin() + state->TrunkCount};
}

void SnowFieldFeature::PushPowderEvents(uint64_t worldId, std::span<const SnowPowderEvent> events)
{
    if (events.empty())
        return;
    std::lock_guard lock(m_Mutex);
    WorldState& state = m_Worlds.GetOrInsert(worldId);
    state.PendingPowderEvents.insert(state.PendingPowderEvents.end(), events.begin(), events.end());
}

bool SnowFieldFeature::IsPowderBusy(uint64_t worldId) const
{
    std::lock_guard lock(m_Mutex);
    const WorldState* state = m_Worlds.Find(worldId);
    return state && (state->PowderSim.IsBusy() || !state->PendingPowderEvents.empty());
}

bool SnowFieldFeature::DeclareTrackField(Rendering::RenderGraph::RGFrame& frame, RenderServices& services,
                                         uint64_t worldId, Rendering::RenderGraph::RGTexture& outTex,
                                         SnowFieldGPU& outUbo)
{
    outTex = {};
    outUbo = {};

    Rendering::IDevice* device = services.GetDevice();
    if (!device)
        return false;

    std::lock_guard lock(m_Mutex);
    WorldState* state = m_Worlds.Find(worldId);
    if (!state)
        return false;

    const uint32_t count = state->TrunkCount;
    outUbo.Meta.y = static_cast<float>(count);
    for (uint32_t i = 0u; i < count; ++i)
        outUbo.Trunks[i] = state->Trunks[i];
    outUbo.Meta.z = state->PowderSim.IsBusy() ? 1.0f : 0.0f;

    if (services.GetProfile().IsCompat())
        return true;

    const uint32_t res = state->TrackField.GetResolution();
    const Mathematics::Vector2 center = state->TrackField.GetCenter();
    outUbo.TrackDomain = {center.x, center.y, state->TrackField.GetWorldSize(), static_cast<float>(res)};

    if (state->TrackTextureName.empty())
        state->TrackTextureName = "SnowTrackField.W" + std::to_string(worldId);

    Rendering::TextureDesc desc{};
    desc.width = res;
    desc.height = res;
    desc.depth = 1u;
    desc.mipLevels = 1u;
    desc.arrayLayers = 1u;
    desc.sampleCount = 1u;
    desc.format = static_cast<uint32_t>(Rendering::TextureFormat::R16G16B16A16_FLOAT);
    desc.usage = static_cast<uint32_t>(Rendering::TextureUsage::TransferDst |
                                       Rendering::TextureUsage::ShaderResource);
    desc.persistent = true;
    desc.debugName = state->TrackTextureName.c_str();

    outTex = frame.ImportPersistentTexture(state->TrackTextureName.c_str(), desc);
    if (!outTex.IsValid())
        return false;

    const Rendering::TextureHandle physical = frame.PhysicalTexture(outTex);
    if (!physical.IsValid())
        return false;

    const bool handleChanged = physical != state->LastTrackPhysical;
    const uint64_t revision = state->TrackField.GetRevision();
    const bool needsUpload = handleChanged || !state->TrackInitialized || revision != state->UploadedTrackRevision;
    if (needsUpload)
    {
        const SnowTrackDirtyRect dirty =
            (handleChanged || !state->TrackInitialized) ? SnowTrackDirtyRect{0u, 0u, res - 1u, res - 1u, true}
                                                        : state->TrackField.ConsumeDirtyRect();
        const uint32_t copyX = dirty.Valid ? dirty.MinX : 0u;
        const uint32_t copyZ = dirty.Valid ? dirty.MinZ : 0u;
        const uint32_t copyW = dirty.Valid ? (dirty.MaxX - dirty.MinX + 1u) : res;
        const uint32_t copyH = dirty.Valid ? (dirty.MaxZ - dirty.MinZ + 1u) : res;

        constexpr size_t kTexelBytes = sizeof(uint16_t) * 4u;
        const size_t srcRowBytes = static_cast<size_t>(copyW) * kTexelBytes;
        const size_t rowAlign = std::max<size_t>(4u, device->GetCapabilities().textureCopyRowPitchAlignment);
        const size_t rowPitch = ((srcRowBytes + rowAlign - 1u) / rowAlign) * rowAlign;
        const size_t totalBytes = rowPitch * static_cast<size_t>(copyH);
        const auto staging = frame.AllocUpload(totalBytes, std::max<uint64_t>(rowAlign, 16u));
        if (staging.Valid())
        {
            const std::span<const SnowTrackCell> cells = state->TrackField.GetCells();
            auto* dst = static_cast<uint8_t*>(staging.Ptr);
            for (uint32_t row = 0u; row < copyH; ++row)
            {
                const uint32_t z = copyZ + row;
                auto* outRow = reinterpret_cast<uint16_t*>(dst + static_cast<size_t>(row) * rowPitch);
                for (uint32_t col = 0u; col < copyW; ++col)
                {
                    const uint32_t x = copyX + col;
                    const SnowTrackCell& cell = cells[static_cast<size_t>(z) * res + x];
                    outRow[col * 4u + 0u] = FloatToHalf(cell.HeightDelta);
                    outRow[col * 4u + 1u] = FloatToHalf(cell.Compaction);
                    outRow[col * 4u + 2u] = FloatToHalf(cell.LooseRim);
                    outRow[col * 4u + 3u] = FloatToHalf(1.0f);
                }
            }
            const auto rgTex = outTex;
            const std::string passName = state->TrackTextureName + ".Upload";
            frame.AddPass(
                passName.c_str(), Rendering::PassPhase::kDefault,
                [rgTex](Rendering::RenderGraph::RGPassBuilder& p)
                {
                    p.Write(rgTex, Rendering::RenderGraph::RGTextureWrite::CopyDst);
                },
                [staging, rgTex, copyX, copyZ, copyW, copyH, rowPitch](Rendering::RenderGraph::RGContext& ctx)
                {
                    if (!ctx.Cmd)
                        return;
                    const auto tex = ctx.GetTexture(rgTex);
                    if (!tex.IsValid())
                        return;
                    ctx.Cmd->CopyBufferToTextureSubresource(
                        staging.Buffer, tex, 0u, 0u, copyW, copyH,
                        staging.Offset, rowPitch, 1u, copyX, copyZ, 0u,
                        Rendering::ResourceState::CopyDest);
                });
            frame.MarkPersistentTextureInitialized(outTex);
            state->LastTrackPhysical = physical;
            state->UploadedTrackRevision = revision;
            state->TrackInitialized = true;
        }
    }

    const uint32_t bindlessIdx = services.Textures().GetBindlessIndex(physical);
    outUbo.Meta.x = bindlessIdx != 0u ? static_cast<float>(bindlessIdx + 1u) : 0.0f;
    return true;
}

bool SnowFieldFeature::EnsureBillowsTexture(Rendering::RenderGraph::RGFrame& frame, RenderServices& services,
                                            Rendering::RenderGraph::RGTexture& outTex)
{
    Rendering::IDevice* device = services.GetDevice();
    if (!device)
        return false;

    if (!m_BillowGenerated)
    {
        m_BillowBytes.resize(static_cast<size_t>(kBillowSize) * kBillowSize * kBillowSize * 4u);
        std::vector<Mathematics::Vector2> slice(static_cast<size_t>(kBillowSize) * kBillowSize);
        for (uint32_t z = 0u; z < kBillowSize; ++z)
        {
            GeneratePowderBillowSlice(kBillowSize, z, slice);
            const size_t sliceOffset = static_cast<size_t>(z) * kBillowSize * kBillowSize * 4u;
            for (size_t i = 0u; i < slice.size(); ++i)
            {
                m_BillowBytes[sliceOffset + i * 4u + 0u] = PackUnorm(slice[i].x);
                m_BillowBytes[sliceOffset + i * 4u + 1u] = PackUnorm(slice[i].y);
                m_BillowBytes[sliceOffset + i * 4u + 2u] = 0u;
                m_BillowBytes[sliceOffset + i * 4u + 3u] = 255u;
            }
        }
        m_BillowGenerated = true;
    }

    Rendering::TextureDesc desc{};
    desc.width = kBillowSize;
    desc.height = kBillowSize;
    desc.depth = kBillowSize;
    desc.mipLevels = 1u;
    desc.arrayLayers = 1u;
    desc.sampleCount = 1u;
    desc.format = static_cast<uint32_t>(Rendering::TextureFormat::RGBA8_UNORM);
    desc.usage = static_cast<uint32_t>(Rendering::TextureUsage::TransferDst |
                                       Rendering::TextureUsage::ShaderResource);
    desc.persistent = true;
    desc.debugName = "SnowPowderBillows3D";

    outTex = frame.ImportPersistentTexture("SnowPowderBillows3D", desc);
    if (!outTex.IsValid())
        return false;

    const Rendering::TextureHandle physical = frame.PhysicalTexture(outTex);
    if (!physical.IsValid())
        return false;

    if (physical != m_LastBillowPhysical)
    {
        const size_t srcRowBytes = static_cast<size_t>(kBillowSize) * 4u;
        const size_t rowAlign = std::max<size_t>(4u, device->GetCapabilities().textureCopyRowPitchAlignment);
        const size_t rowPitch = ((srcRowBytes + rowAlign - 1u) / rowAlign) * rowAlign;
        const size_t totalBytes = rowPitch * kBillowSize * kBillowSize;
        const auto staging = frame.AllocUpload(totalBytes, std::max<uint64_t>(rowAlign, 16u));
        if (staging.Valid())
        {
            auto* dst = static_cast<uint8_t*>(staging.Ptr);
            for (uint32_t z = 0u; z < kBillowSize; ++z)
            {
                for (uint32_t y = 0u; y < kBillowSize; ++y)
                {
                    const size_t srcOff = (static_cast<size_t>(z) * kBillowSize + y) * srcRowBytes;
                    const size_t dstOff = (static_cast<size_t>(z) * kBillowSize + y) * rowPitch;
                    std::memcpy(dst + dstOff, m_BillowBytes.data() + srcOff, srcRowBytes);
                }
            }
            const auto rgTex = outTex;
            frame.AddPass(
                "SnowPowderBillows3D.Upload", Rendering::PassPhase::kDefault,
                [rgTex](Rendering::RenderGraph::RGPassBuilder& p)
                {
                    p.Write(rgTex, Rendering::RenderGraph::RGTextureWrite::CopyDst);
                },
                [staging, rgTex, rowPitch](Rendering::RenderGraph::RGContext& ctx)
                {
                    if (!ctx.Cmd)
                        return;
                    const auto tex = ctx.GetTexture(rgTex);
                    if (!tex.IsValid())
                        return;
                    ctx.Cmd->CopyBufferToTextureSubresource(
                        staging.Buffer, tex, 0u, 0u, kBillowSize, kBillowSize,
                        staging.Offset, rowPitch, kBillowSize, 0u, 0u, 0u,
                        Rendering::ResourceState::CopyDest);
                });
            frame.MarkPersistentTextureInitialized(outTex);
            m_LastBillowPhysical = physical;
        }
    }
    return true;
}

SnowPowderRenderResources SnowFieldFeature::DeclarePowderResources(
    Rendering::RenderGraph::RGFrame& frame, RenderServices& services, uint64_t worldId,
    const SnowGPU& snow, const Mathematics::Vector3& focusWorld,
    const Mathematics::Vector3& windVelocity, const Mathematics::Vector3& toSunDirection,
    float groundY, float deltaSeconds)
{
    SnowPowderRenderResources out{};
    if (snow.Cover.x * snow.Optics.w <= 0.005f)
        return out;

    Rendering::IDevice* device = services.GetDevice();
    if (!device)
        return out;

    std::lock_guard lock(m_Mutex);
    WorldState& state = m_Worlds.GetOrInsert(worldId);

    // Step at most once per frame even when multiple views render the same world.
    const uint64_t frameIndex = frame.FrameIndex();
    if (state.LastPowderStepFrame != frameIndex)
    {
        state.LastPowderStepFrame = frameIndex;

        // Trigger impulses automatically for newly started SnowGPU.Kicks.
        for (size_t i = 0u; i < snow.Kicks.size(); ++i)
        {
            const Mathematics::Vector4 kick = snow.Kicks[i];
            if (kick.x >= 1.0f && kick.x <= static_cast<float>(snow.Prints.size()) &&
                (state.LastKicks[i].x != kick.x || kick.y < state.LastKicks[i].y))
            {
                const auto& mark = snow.Prints[static_cast<size_t>(kick.x) - 1u];
                state.PowderSim.Push({mark.x, mark.y + 0.08f, mark.z}, 0.35f,
                                     {0.0f, 0.8f * kick.z, 0.0f}, 1.2f * kick.z, 0.38f);
            }
            state.LastKicks[i] = kick;
        }

        // Trigger impulses automatically for newly started SnowGPU.Releases.
        for (size_t i = 0u; i < snow.Releases.size(); ++i)
        {
            const Mathematics::Vector4 rel = snow.Releases[i];
            if (rel.w >= 1.0f &&
                (state.LastReleases[i].w < 1.0f || rel.w < state.LastReleases[i].w ||
                 std::abs(rel.x - state.LastReleases[i].x) > 0.05f ||
                 std::abs(rel.z - state.LastReleases[i].z) > 0.05f))
            {
                state.PowderSim.Push({rel.x, rel.y, rel.z}, 0.55f,
                                     {windVelocity.x * 0.25f, -1.2f, windVelocity.z * 0.25f}, 0.65f, 0.65f);
            }
            state.LastReleases[i] = rel;
        }

        for (const SnowPowderEvent& evt : state.PendingPowderEvents)
            state.PowderSim.Push(evt.Position, evt.Radius, evt.Velocity, evt.OutwardSpeed, evt.Amount);
        state.PendingPowderEvents.clear();

        state.PowderSim.CenterAround(focusWorld, groundY);
        state.PowderSim.Step(deltaSeconds, windVelocity, toSunDirection, groundY, true);
    }

    if (!state.PowderSim.IsBusy())
        return out;

    const std::span<const uint8_t> volume = state.PowderSim.GetPackedVolumeRgba8();
    if (volume.size() != static_cast<size_t>(SnowPowderSim::kWidth) * SnowPowderSim::kHeight *
                             SnowPowderSim::kDepth * 4u)
    {
        return out;
    }

    if (!EnsureBillowsTexture(frame, services, out.BillowsTex))
        return {};

    if (state.PowderTextureName.empty())
        state.PowderTextureName = "SnowPowderVolume3D.W" + std::to_string(worldId);

    Rendering::TextureDesc desc{};
    desc.width = SnowPowderSim::kWidth;
    desc.height = SnowPowderSim::kHeight;
    desc.depth = SnowPowderSim::kDepth;
    desc.mipLevels = 1u;
    desc.arrayLayers = 1u;
    desc.sampleCount = 1u;
    desc.format = static_cast<uint32_t>(Rendering::TextureFormat::RGBA8_UNORM);
    desc.usage = static_cast<uint32_t>(Rendering::TextureUsage::TransferDst |
                                       Rendering::TextureUsage::ShaderResource);
    desc.persistent = true;
    desc.debugName = state.PowderTextureName.c_str();

    out.VolumeTex = frame.ImportPersistentTexture(state.PowderTextureName.c_str(), desc);
    if (!out.VolumeTex.IsValid())
        return {};

    const Rendering::TextureHandle physical = frame.PhysicalTexture(out.VolumeTex);
    if (!physical.IsValid())
        return {};

    const uint64_t rev = state.PowderSim.GetRevision();
    if (physical != state.LastPowderPhysical || rev != state.UploadedPowderRevision)
    {
        const size_t srcRowBytes = static_cast<size_t>(SnowPowderSim::kWidth) * 4u;
        const size_t rowAlign = std::max<size_t>(4u, device->GetCapabilities().textureCopyRowPitchAlignment);
        const size_t rowPitch = ((srcRowBytes + rowAlign - 1u) / rowAlign) * rowAlign;
        const size_t totalBytes = rowPitch * SnowPowderSim::kHeight * SnowPowderSim::kDepth;
        const auto staging = frame.AllocUpload(totalBytes, std::max<uint64_t>(rowAlign, 16u));
        if (staging.Valid())
        {
            auto* dst = static_cast<uint8_t*>(staging.Ptr);
            for (uint32_t z = 0u; z < SnowPowderSim::kDepth; ++z)
            {
                for (uint32_t y = 0u; y < SnowPowderSim::kHeight; ++y)
                {
                    const size_t srcOff = (static_cast<size_t>(z) * SnowPowderSim::kHeight + y) * srcRowBytes;
                    const size_t dstOff = (static_cast<size_t>(z) * SnowPowderSim::kHeight + y) * rowPitch;
                    std::memcpy(dst + dstOff, volume.data() + srcOff, srcRowBytes);
                }
            }
            const auto rgTex = out.VolumeTex;
            const std::string passName = state.PowderTextureName + ".Upload";
            frame.AddPass(
                passName.c_str(), Rendering::PassPhase::kDefault,
                [rgTex](Rendering::RenderGraph::RGPassBuilder& p)
                {
                    p.Write(rgTex, Rendering::RenderGraph::RGTextureWrite::CopyDst);
                },
                [staging, rgTex, rowPitch](Rendering::RenderGraph::RGContext& ctx)
                {
                    if (!ctx.Cmd)
                        return;
                    const auto tex = ctx.GetTexture(rgTex);
                    if (!tex.IsValid())
                        return;
                    ctx.Cmd->CopyBufferToTextureSubresource(
                        staging.Buffer, tex, 0u, 0u, SnowPowderSim::kWidth, SnowPowderSim::kHeight,
                        staging.Offset, rowPitch, SnowPowderSim::kDepth, 0u, 0u, 0u,
                        Rendering::ResourceState::CopyDest);
                });
            frame.MarkPersistentTextureInitialized(out.VolumeTex);
            state.LastPowderPhysical = physical;
            state.UploadedPowderRevision = rev;
        }
    }

    out.GridCorner = state.PowderSim.GetCorner();
    out.GridSize = state.PowderSim.GetSize();
    out.AgeSeconds = state.PowderSim.GetAgeSeconds();
    out.Valid = true;
    return out;
}

} // namespace GameEngine::Engine::Renderer
