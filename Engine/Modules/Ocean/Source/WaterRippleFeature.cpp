#include "Ocean/WaterRippleFeature.h"
#include "Engine/Rendering/RainWaterGrid.h"
#include "LocalWaterPipelines.h"

#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Engine/Rendering/Pipeline/ViewExposureHistory.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/SkyRenderFeature.h"
#include "Logger/Logger.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/Passes/MsaaColorResolvePass.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "Types/FlatSet.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace GameEngine::Ocean
{
namespace
{
constexpr uint32_t kPoolGridDivisions = 32u;

struct WaterRipplePoolPushConstants
{
    Mathematics::Vector4 BoundsXZ{0.0f, 0.0f, 1.0f, 1.0f};
    Mathematics::Vector4 WaterParams{0.0f, 0.25f, 2.0f, static_cast<float>(kPoolGridDivisions)};
    Mathematics::Vector4 SunDirInt{0.45f, 0.78f, 0.43f, 1.25f};
    Mathematics::Vector4 TintAndFade{0.08f, 0.26f, 0.34f, 0.06f};
};
static_assert(sizeof(WaterRipplePoolPushConstants) == 64, "Must match WaterRipplePoolPC in water_ripple_pool shaders");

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
            state.PoolName = (snap.LakeRain ? "LakeRain.W" : "WaterRipple.W") + std::to_string(worldId) + ".E" + std::to_string(snap.EntityBits);
        state.WaterY = snap.WaterY;
        state.NormalStrength = std::isfinite(snap.NormalStrength) ? std::max(0.0f, snap.NormalStrength) : 2.0f;
        state.InteractionHeightBand =
            std::isfinite(snap.InteractionHeightBand) ? std::max(0.05f, snap.InteractionHeightBand) : 1.0f;
        state.RenderStandaloneSurface = snap.RenderStandaloneSurface;
        state.Rain = snap.Rain;

        const uint64_t digest = HashPoolDesc(snap.Desc);
        bool dirty = false;
        if (!state.Sim.IsConfigured() || state.ConfigDigest != digest)
        {
            if (!(snap.LakeRain && state.Sim.ScrollRainDomain(snap.Desc)) && !state.Sim.Configure(snap.Desc))
                continue;
            state.ConfigDigest = digest;
            dirty = true;
        }

        for (const auto& imp : impulses)
        {
            if (imp.DropDiameter > 0)
            {
                if (imp.RainTarget == snap.EntityBits)
                    dirty |= state.Sim.DisplaceDrop(imp.ToX, imp.ToZ, imp.DropDiameter, imp.Strength);
                continue;
            }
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

float PoolRainResponse::Probability(const WaterRipplePoolDesc& desc) const
{
    const auto span = desc.BoundsMaxXZ - desc.BoundsMinXZ;
    constexpr float cell = Engine::Renderer::RainWaterGrid::CellSize;
    const float cells = span.x * span.y / (cell * cell);
    return Math::Clamp01(Rate / std::max(0.001f, cells * 0.875f * 0.95f));
}

float PoolRainResponse::SizeScale() const { return std::clamp(Radius / 0.16f, 0.0f, 2.0f); }
float PoolRainResponse::StrengthScale() const { return std::clamp(Strength / 0.035f, 0.0f, 2.0f); }

bool WaterRippleFeature::ResolveRainResponse(uint64_t worldId, float x, float y, float z, float selection,
                                               float& diameter, float& strength) const
{
    std::lock_guard lock(m_Mutex);
    for (const auto& [key, state] : m_Pools)
    {
        if (key.WorldId != worldId || std::abs(y - state.WaterY) > state.InteractionHeightBand ||
            !state.Sim.IsWetWorld(x, z))
            continue;
        diameter *= state.Rain.SizeScale();
        strength *= selection < state.Rain.Probability(state.Sim.Desc()) ? state.Rain.StrengthScale() : 0.0f;
        return true;
    }
    return false;
}

void WaterRippleFeature::ApplyRainContacts(uint64_t worldId, Engine::Renderer::RainWaterGrid& grid) const
{
    std::lock_guard lock(m_Mutex);
    for (const auto& [key, state] : m_Pools)
    {
        if (key.WorldId != worldId || !state.Sim.IsConfigured())
            continue;
        const auto& lo = state.Sim.Desc().BoundsMinXZ;
        const auto& hi = state.Sim.Desc().BoundsMaxXZ;
        // The primary clock averages 0.875 cycles per second at 0.95 speed.
        const float probability = state.Rain.Probability(state.Sim.Desc());
        for (size_t i = 0; i < grid.Centers.size(); ++i)
        {
            const auto& p = grid.Centers[i];
            const float shore = std::min({p.x - lo.x, hi.x - p.x, p.y - lo.y, hi.y - p.y});
            if (shore <= 0.0f)
                continue;
            auto& hit = grid.Hits[i];
            if (state.RenderStandaloneSurface)
                hit.SetSurface(state.WaterY + state.Sim.SampleHeightWorld(p.x, p.y), shore);
            if (hit.ShoreDistance <= 0.0f || std::abs(hit.Height - state.WaterY) > state.InteractionHeightBand)
                continue;
            hit.Probability = probability;
            hit.Size = state.Rain.SizeScale();
            hit.Strength *= state.Rain.StrengthScale();
        }
    }
}

bool WaterRippleFeature::InjectPoolSplash(uint64_t worldId, uint64_t poolEntityBits,
                                          float worldX, float worldZ,
                                          float radiusMeters, float strength)
{
    std::lock_guard lock(m_Mutex);
    auto* state = m_Pools.Find({worldId, poolEntityBits});
    if (!state || !state->Sim.IsConfigured())
        return false;
    if (!state->Sim.AddSplashWorld(worldX, worldZ, radiusMeters, strength))
        return false;
    state->Sim.BakeNormalHeightRGBA8(state->PendingRgba, state->NormalStrength);
    ++state->Revision;
    return true;
}

bool WaterRippleFeature::ClearPoolRipples(uint64_t worldId, uint64_t poolEntityBits)
{
    std::lock_guard lock(m_Mutex);
    auto* state = m_Pools.Find({worldId, poolEntityBits});
    if (!state || !state->Sim.IsConfigured())
        return false;
    state->Sim.Clear();
    state->Sim.BakeNormalHeightRGBA8(state->PendingRgba, state->NormalStrength);
    ++state->Revision;
    return true;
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

float WaterRippleFeature::SampleAnyHeightWorld(uint64_t worldId, float worldX, float worldY, float worldZ) const
{
    std::lock_guard lock(m_Mutex);
    for (const auto& [key, state] : m_Pools)
    {
        if (key.WorldId != worldId || !state.Sim.IsConfigured())
            continue;
        if (std::abs(worldY - state.WaterY) > std::max(0.05f, state.InteractionHeightBand))
            continue;
        const auto& d = state.Sim.Desc();
        if (worldX >= d.BoundsMinXZ.x && worldX <= d.BoundsMaxXZ.x &&
            worldZ >= d.BoundsMinXZ.y && worldZ <= d.BoundsMaxXZ.y)
        {
            return state.Sim.SampleHeightWorld(worldX, worldZ);
        }
    }
    return 0.0f;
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

bool WaterRippleFeature::HasPoolsInWorld(uint64_t worldId) const
{
    std::lock_guard lock(m_Mutex);
    for (const auto& [key, state] : m_Pools)
    {
        if (key.WorldId == worldId && state.Sim.IsConfigured())
            return true;
    }
    return false;
}

bool WaterRippleFeature::DeclarePoolUploadLocked(Rendering::RenderGraph::RGFrame& frame, Rendering::IDevice& device,
                                                 PoolState& state, WaterRippleGpuBinding& outBinding)
{
    outBinding = {};
    if (!state.Sim.IsConfigured())
        return false;
    const uint32_t w = state.Sim.Width();
    const uint32_t h = state.Sim.Height();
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
    desc.debugName = state.PoolName.c_str();

    outBinding.Texture = frame.ImportPersistentTexture(state.PoolName.c_str(), desc);
    if (!outBinding.Texture.IsValid())
        return false;
    const Rendering::TextureHandle physical = frame.PhysicalTexture(outBinding.Texture);
    if (!physical.IsValid())
        return false;

    const auto& d = state.Sim.Desc();
    const float spanX = std::max(1e-4f, d.BoundsMaxXZ.x - d.BoundsMinXZ.x);
    const float spanZ = std::max(1e-4f, d.BoundsMaxXZ.y - d.BoundsMinXZ.y);
    outBinding.Handle = physical;
    outBinding.BoundsXZ = {d.BoundsMinXZ.x, d.BoundsMinXZ.y, 1.0f / spanX, 1.0f / spanZ};
    outBinding.WaterParams = {state.WaterY, d.MaxAmplitude, state.NormalStrength, state.Sim.PeakAmplitude()};
    outBinding.InteractionHeightBand = state.InteractionHeightBand;
    outBinding.Revision = state.Revision;
    outBinding.RenderStandaloneSurface = state.RenderStandaloneSurface;

    const size_t expectedBytes = size_t(w) * size_t(h) * 4u;
    const bool handleChanged = physical != state.LastPhysicalHandle;
    const bool needsUpload =
        (handleChanged || state.UploadedRevision != state.Revision) && state.PendingRgba.size() == expectedBytes;

    if (needsUpload)
    {
        const size_t srcRowBytes = size_t(w) * 4u;
        const size_t rowAlign = std::max<size_t>(4u, device.GetCapabilities().textureCopyRowPitchAlignment);
        const size_t rowPitch = ((srcRowBytes + rowAlign - 1u) / rowAlign) * rowAlign;
        const size_t totalBytes = rowPitch * size_t(h);
        const auto staging = frame.AllocUpload(totalBytes, std::max<uint64_t>(rowAlign, 16u));
        if (staging.Valid())
        {
            auto* dst = static_cast<uint8_t*>(staging.Ptr);
            for (uint32_t y = 0; y < h; ++y)
                std::memcpy(dst + size_t(y) * rowPitch, state.PendingRgba.data() + size_t(y) * srcRowBytes, srcRowBytes);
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
    return DeclarePoolUploadLocked(frame, *device, *state, outBinding);
}

bool WaterRippleFeature::DeclareAllUploadsRG(Rendering::RenderGraph::RGFrame& frame, uint64_t worldId,
                                             std::vector<WaterRippleGpuBinding>& outBindings)
{
    outBindings.clear();
    std::lock_guard lock(m_Mutex);
    if (!m_Services)
        return false;
    auto* device = m_Services->GetDevice();
    if (!device)
        return false;
    for (auto& [key, state] : m_Pools)
    {
        if (key.WorldId != worldId || !state.Sim.IsConfigured())
            continue;
        WaterRippleGpuBinding binding{};
        if (DeclarePoolUploadLocked(frame, *device, state, binding))
            outBindings.push_back(binding);
    }
    return !outBindings.empty();
}

bool WaterRippleFeature::DeclareActivePoolsForWorldRG(Rendering::RenderGraph::RGFrame& frame, uint64_t worldId,
                                                       const Mathematics::Vector3& focusPosWS, uint32_t maxPools,
                                                       std::vector<WaterRippleGpuBinding>& outBindings)
{
    outBindings.clear();
    if (maxPools == 0u)
        return false;
    std::lock_guard lock(m_Mutex);
    if (!m_Services)
        return false;
    auto* device = m_Services->GetDevice();
    if (!device)
        return false;

    struct Candidate
    {
        PoolState* State = nullptr;
        float DistSq = std::numeric_limits<float>::max();
        float Peak = 0.0f;
        float CenterDistSq = std::numeric_limits<float>::max();
    };
    std::vector<Candidate> candidates;
    for (auto& [key, state] : m_Pools)
    {
        if (key.WorldId != worldId || !state.Sim.IsConfigured())
            continue;
        const auto& d = state.Sim.Desc();
        const float cx = std::clamp(focusPosWS.x, d.BoundsMinXZ.x, d.BoundsMaxXZ.x);
        const float cz = std::clamp(focusPosWS.z, d.BoundsMinXZ.y, d.BoundsMaxXZ.y);
        const float dx = focusPosWS.x - cx;
        const float dz = focusPosWS.z - cz;
        const float distSq = dx * dx + dz * dz;
        const float peak = state.Sim.PeakAmplitude();
        const float midX = 0.5f * (d.BoundsMinXZ.x + d.BoundsMaxXZ.x);
        const float midZ = 0.5f * (d.BoundsMinXZ.y + d.BoundsMaxXZ.y);
        const float centerDistSq =
            (focusPosWS.x - midX) * (focusPosWS.x - midX) + (focusPosWS.z - midZ) * (focusPosWS.z - midZ);
        candidates.push_back({&state, distSq, peak, centerDistSq});
    }
    if (candidates.empty())
        return false;

    std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
        if (std::abs(a.DistSq - b.DistSq) > 1e-4f)
            return a.DistSq < b.DistSq;
        if (std::abs(a.Peak - b.Peak) > 1e-5f)
            return a.Peak > b.Peak;
        return a.CenterDistSq < b.CenterDistSq;
    });

    const size_t limit = std::min<size_t>(candidates.size(), maxPools);
    outBindings.reserve(limit);
    for (size_t i = 0; i < limit; ++i)
    {
        WaterRippleGpuBinding binding{};
        if (DeclarePoolUploadLocked(frame, *device, *candidates[i].State, binding))
            outBindings.push_back(binding);
    }
    return !outBindings.empty();
}

bool WaterRippleFeature::DeclareActivePoolForWorldRG(Rendering::RenderGraph::RGFrame& frame, uint64_t worldId,
                                                     const Mathematics::Vector3& focusPosWS,
                                                     WaterRippleGpuBinding& outBinding)
{
    outBinding = {};
    std::vector<WaterRippleGpuBinding> bindings;
    if (!DeclareActivePoolsForWorldRG(frame, worldId, focusPosWS, 1u, bindings) || bindings.empty())
        return false;
    outBinding = bindings.front();
    return true;
}

bool WaterRippleFeature::EnsureRenderPipeline(Rendering::IDevice& device)
{
    using namespace Rendering;
    if (m_PipelineDevice != &device)
    {
        m_PipelineDevice = &device;
        m_PoolPipelineId = {};
        m_PipelineAttempted = false;
        m_PipelineReady = false;
    }
    if (m_PipelineAttempted)
        return m_PipelineReady;
    m_PipelineAttempted = true;

    ShaderPackage pkg{};
    std::string err;
    if (!LoadShaderPkg("Shaders/water_ripple_pool.shaderpkg", device.PreferredShaderSource(), pkg, &err))
    {
        Logger::Log::Warning("WaterRippleFeature: failed to load Shaders/water_ripple_pool.shaderpkg: {}", err);
        return false;
    }
    const auto itVs = pkg.stageBytes.find("vs");
    const auto itFs = pkg.stageBytes.find("fs");
    if (itVs == pkg.stageBytes.end() || itVs->second.empty() ||
        itFs == pkg.stageBytes.end() || itFs->second.empty())
        return false;

    constexpr uint32_t kVertFrag = kShaderStageVertex | kShaderStageFragment;
    DescriptorSetLayoutDesc set0{};
    set0.bindings = {
        {0u, DescriptorType::CombinedImageSampler, 1u, kVertFrag}, // uRippleMap
        {7u, DescriptorType::UniformBuffer, 1u, kVertFrag},        // ViewParams
    };
    set0.bindings[0].imageFilterableFloat = true;
    set0.debugName = "WaterRipplePool.Set0";

    m_PoolSet0Desc = {};
    m_PoolSet0Desc.layout = set0;
    m_PoolSet0Desc.transient = true;
    m_PoolSet0Desc.debugName = "WaterRipplePool.Set0.DS";

    PipelineDesc pipe{};
    pipe.type = PipelineType::Graphics;
    pipe.vertexShader = itVs->second;
    pipe.pixelShader = itFs->second;
    pipe.descriptorSetLayouts.push_back(set0);
    pipe.pushConstantSize = sizeof(WaterRipplePoolPushConstants);
    pipe.pushConstantStagesMask = kVertFrag;
    pipe.rasterizationSamples = 1u;
    pipe.EnableDepthTest(true, CompareOp::GreaterOrEqual);
    pipe.depthStencilState.depthWriteEnable = false;
    pipe.SetCullingMode(CullModeFlagBits::None);
    pipe.EnableBlending(true, BlendFactor::SrcAlpha, BlendFactor::OneMinusSrcAlpha);
    pipe.AddDynamicState(DynamicState::Viewport);
    pipe.AddDynamicState(DynamicState::Scissor);
    pipe.debugName = "WaterRipplePool_Pipe";

    m_PoolPipelineId = PipelineDescTranslator::InternGraphics(device, pipe);
    m_PipelineReady = m_PoolPipelineId.IsValid();
    return m_PipelineReady;
}

void WaterRippleFeature::RequestPoolRenderPipeline(Rendering::IDevice& device,
                                                   const Rendering::PipelineFormatKey& formats)
{
    if (!EnsureRenderPipeline(device))
        return;
    device.RequestGraphicsPipeline(m_PoolPipelineId, formats);
}

void WaterRippleFeature::DeclarePoolsRenderRG(Engine::Renderer::Pipeline::ViewDeclare& d)
{
    using namespace Rendering;
    auto* device = d.Services.GetDevice();
    if (!device || !d.ViewColor.IsValid())
        return;
    const auto viewParams = d.ResolveBuffer(Engine::Renderer::Pipeline::Names::Res::ViewParams);
    if (!viewParams.IsValid())
        return;

    bool canResolveColor = false;
    const auto colorTarget = LocalWaterColorTarget(d, canResolveColor);

    // A standalone draw may be the only consumer of an upload. Defer before its revision is
    // marked uploaded. A pool used only for another surface needs no standalone pipeline.
    if (d.View.purpose == ViewPurpose::EditorScene && device->BuildsPipelineRequestsOffCallingThread())
    {
        {
            std::lock_guard lock(m_Mutex);
            const bool standalone = std::any_of(m_Pools.begin(), m_Pools.end(), [&d](const auto& entry) {
                return entry.first.WorldId == d.View.worldId && entry.second.RenderStandaloneSurface &&
                       entry.second.Sim.IsConfigured();
            });
            if (!standalone)
                return;
        }
        if (!EnsureRenderPipeline(*device) || !LocalWaterPipelineReady(d, m_PoolPipelineId, colorTarget, d.ViewDepth, nullptr, {}))
            return;
    }

    std::vector<WaterRippleGpuBinding> bindings;
    if (!DeclareAllUploadsRG(d.Frame, d.View.worldId, bindings) || bindings.empty())
        return;
    std::erase_if(bindings, [](const WaterRippleGpuBinding& b) { return !b.RenderStandaloneSurface; });
    if (bindings.empty())
        return;
    if (!EnsureRenderPipeline(*device))
        return;

    const SamplerHandle linearSampler = d.Services.Textures().GetSampler(SamplerPreset::LinearClamp);
    if (!linearSampler.IsValid())
        return;

    Mathematics::Vector4 sunDirInt{0.45f, 0.78f, 0.43f, 1.25f};
    if (const auto* sky = d.Services.GetFeature<Engine::Renderer::SkyRenderFeature>();
        sky && sky->HasActiveSettings())
    {
        const auto& s = sky->GetSettings();
        const float sx = s.scatteringSunDir[0];
        const float sy = s.scatteringSunDir[1];
        const float sz = s.scatteringSunDir[2];
        const float len = std::sqrt(sx * sx + sy * sy + sz * sz);
        if (len > 1e-4f)
            sunDirInt = {sx / len, sy / len, sz / len, std::clamp(s.sunSourceIntensity * 0.25f, 0.2f, 2.5f)};
    }

    const auto& colorDesc = d.Frame.Graph().ResourceDesc(d.ViewColor.Id);
    const uint32_t vpW = colorDesc.Width;
    const uint32_t vpH = colorDesc.Height;
    if (vpW == 0u || vpH == 0u)
        return;

    const bool hasDepth = d.ViewDepth.IsValid();
    const auto depthTarget = d.ViewDepth;
    const GraphicsPipelineId pipeId = m_PoolPipelineId;
    const DescriptorSetDesc set0Desc = m_PoolSet0Desc;

    const auto poolPass = d.Frame.AddPass(
        d.PassName("WaterRipplePools").c_str(), PassPhase::kDefault,
        [bindings, colorTarget, depthTarget, hasDepth, pipeId](RenderGraph::RGPassBuilder& p) {
            p.UsePipeline(pipeId);
            for (const auto& b : bindings)
                p.Read(b.Texture, RenderGraph::RGTextureRead::SampledVertex);
            p.AttachColor(0u, colorTarget,
                          {.Load = RenderGraph::RGLoadOp::Load, .Store = RenderGraph::RGStoreOp::Store});
            if (hasDepth)
            {
                p.AttachDepth(depthTarget,
                              {.Load = RenderGraph::RGLoadOp::Load, .Store = RenderGraph::RGStoreOp::None},
                              RenderGraph::RGDepthAccess::ReadOnly);
            }
        },
        [bindings, viewParams, linearSampler, sunDirInt, vpW, vpH, pipeId, set0Desc](RenderGraph::RGContext& ctx) {
            auto* dev = ctx.GetDevice();
            auto* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const auto pipe = ctx.GetOrCreatePipelineVariant(pipeId);
            if (!pipe.IsValid())
                return;

            cl->SetPipeline(pipe);
            cl->SetViewport(0.0f, 0.0f, static_cast<float>(vpW), static_cast<float>(vpH));
            cl->SetScissor(0, 0, vpW, vpH);

            constexpr uint32_t kVertexCount = kPoolGridDivisions * kPoolGridDivisions * 6u;
            for (const auto& b : bindings)
            {
                const auto rippleTex = ctx.GetTexture(b.Texture);
                if (!rippleTex.IsValid())
                    continue;
                auto ds = dev->CreateDescriptorSet(set0Desc);
                if (!ds.IsValid())
                    continue;
                dev->UpdateCombinedImageSamplerBinding(ds, 0u, rippleTex, linearSampler);
                dev->UpdateBufferBinding(ds, 7u, viewParams.Buffer, viewParams.Offset, viewParams.Size);

                const float spanX = (b.BoundsXZ.z > 1e-6f) ? (1.0f / b.BoundsXZ.z) : 1.0f;
                const float spanZ = (b.BoundsXZ.w > 1e-6f) ? (1.0f / b.BoundsXZ.w) : 1.0f;
                WaterRipplePoolPushConstants pc{};
                pc.BoundsXZ = {b.BoundsXZ.x, b.BoundsXZ.y, spanX, spanZ};
                pc.WaterParams = {b.WaterParams.x, b.WaterParams.y, b.WaterParams.z,
                                  static_cast<float>(kPoolGridDivisions)};
                pc.SunDirInt = sunDirInt;
                cl->SetPushConstants(pc);
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->Draw(kVertexCount, 1u, 0u, 0u);
            }
        });

    if (canResolveColor && poolPass.IsValid())
    {
        const auto exposureHistory = Engine::Renderer::Pipeline::ResolveViewExposureHistory(d);
        if (exposureHistory.IsValid())
        {
            const auto resolveView = Engine::Renderer::Pipeline::MsaaResolveViewBuffersFor(
                viewParams, exposureHistory, d.Services.GetDefaultPlaceholderBuffer());
            Rendering::Passes::AddMsaaColorResolvePassRG(
                d.Frame, d.ViewColor, d.ViewResolve, d.ViewBloomSampleDelta, resolveView,
                d.PassName("WaterRipplePoolsColorResolve").c_str());
        }
    }
}

} // namespace GameEngine::Ocean
