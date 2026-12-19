#include "RuntimeVirtualTextureDepthFeedback.h"

#include "Engine/Rendering/RenderOrigin.h"
#include "Logger/Logger.h"
#include "Mathematics/MatrixOps.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Core/PassPhase.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <algorithm>
#include <cstdlib>
#include <string_view>

namespace GameEngine::Engine::Renderer
{
namespace RG = Rendering::RenderGraph;
namespace
{
constexpr uint32 kGroupsX = 8u;
constexpr uint32 kGroupsY = 5u;
constexpr uint32 kSampleCount = kGroupsX * kGroupsY * 64u;

struct FeedbackPush
{
    Mathematics::Matrix4x4 Inverse;
    Mathematics::Vector4 Origin;
    Mathematics::Vector4 Extent;
    uint32 Grid[4];
    uint32 Config[4];
};
static_assert(sizeof(FeedbackPush) == 128u);
} // namespace

bool RuntimeVirtualTextureDepthFeedback::NeedsRefresh(const RuntimeVirtualTextureMapping& mapping,
                                                      const Stamp& current) const
{
    // Called only while a completed result is usable. Bound the time between
    // probes even at rest so moving occluders still change the working set.
    const uint64 elapsed = current.Sequence - Requested.Sequence;
    if (elapsed >= 3u || current.View != Requested.View || current.ProjectionScale != Requested.ProjectionScale)
        return true;
    const auto delta = current.Eye - Requested.Eye;
    const float distanceSquared = delta.x * delta.x + delta.y * delta.y + delta.z * delta.z;
    const float turn = std::max((current.Forward - Requested.Forward).Length(), (current.Up - Requested.Up).Length());
    if (distanceSquared == 0.0f && turn == 0.0f)
        return false;

    // Coalesce one small step. Keep sampling every frame during faster
    // travel, and when the previous readback is already near expiry.
    const float halfPage = 0.5f * mapping.TexelWorldSize(0u) * mapping.Desc().PageSize;
    return elapsed >= 2u || distanceSquared >= halfPage * halfPage || turn >= 0.025f ||
           current.Sequence - Last.Sequence >= Ring.Count() - 1u;
}

bool RuntimeVirtualTextureDepthFeedback::Update(Rendering::IDevice& device,
                                                const RuntimeVirtualTextureMapping& mapping,
                                                const Stamp& current)
{
    if (!Ring.IsInitialized())
        return false;
    Stamp stamp{};
    const auto* samples = static_cast<const uint32*>(Ring.MapNewestReady(&device, &stamp));
    const auto tail = mapping.MipCount() - 1u;
    if (samples)
    {
        Last = stamp;
        const bool changed = PreviousSamples.empty() ||
            !std::equal(PreviousSamples.begin(), PreviousSamples.end(), samples);
        if (changed)
            PreviousSamples.assign(samples, samples + kSampleCount);
        Ring.Unmap(&device);
        if (changed)
        {
            Pages.clear();
            // The shader packs six bits per axis for the maximum 64 x 64 grid.
            // Reuse the histogram and clear just the bins touched last frame.
            Counts.resize(mapping.MipCount() * 4096u);
            for (const uint32 key : Keys)
                Counts[key] = 0u;
            Keys.clear();
            for (const uint32 key : PreviousSamples)
            {
                if (key < Counts.size() && ++Counts[key] == 1u)
                    Keys.push_back(key);
            }
            const size_t limit = std::min<size_t>(Keys.size(), mapping.Desc().PhysicalPages);
            std::partial_sort(Keys.begin(), Keys.begin() + limit, Keys.end(), [&](uint32 a, uint32 b)
            {
                return Counts[a] != Counts[b] ? Counts[a] > Counts[b] : a < b;
            });
            for (size_t i = 0; i < limit && Pages.size() < mapping.Desc().PhysicalPages; ++i)
            {
                const auto key = Keys[i];
                const RuntimeVirtualTexturePageKey page{key >> 12u, key & 63u, (key >> 6u) & 63u};
                if (page.X >= mapping.PagesX(page.Mip) || page.Y >= mapping.PagesY(page.Mip))
                    continue;
                // A truncated pyramid can have several tail tiles. Keep the
                // ancestor of the busiest page, even in a one-layer cache.
                if (Pages.empty())
                {
                    const uint32 shift = tail - page.Mip;
                    Pages.push_back({tail, page.X >> shift, page.Y >> shift});
                }
                if (page != Pages.front() && Pages.size() < mapping.Desc().PhysicalPages)
                    Pages.push_back(page);
            }
        }
    }
    // A cut must not evict today's visible pages with an old depth image.
    const auto delta = current.Eye - Last.Eye;
    const float tolerance = mapping.TexelWorldSize(0u) * mapping.Desc().PageSize;
    return !Pages.empty() && Last.View == current.View &&
           current.Sequence - Last.Sequence <= Ring.Count() &&
           delta.x * delta.x + delta.y * delta.y + delta.z * delta.z <= tolerance * tolerance &&
           (current.Forward - Last.Forward).Length() < 0.25f &&
           (current.Up - Last.Up).Length() < 0.25f && current.ProjectionScale == Last.ProjectionScale;
}

void RuntimeVirtualTextureDepthPipeline::Release(Rendering::IDevice* device)
{
    if (device && m_Sampler.IsValid())
        device->DestroySampler(m_Sampler);
    *this = {};
}

bool RuntimeVirtualTextureDepthPipeline::Initialize(Rendering::IDevice& device)
{
    if (m_Attempted)
        return m_Pipeline.IsValid() && m_Sampler.IsValid();
    m_Attempted = true;
    const char* mode = std::getenv("GE_RVT_GPU_FEEDBACK");
    if (mode && std::string_view(mode) == "0")
        return false;
    Rendering::ShaderPackage pkg{};
    std::string error;
    if (!Rendering::LoadShaderPkg("Shaders/runtime_virtual_texture_feedback.shaderpkg",
                                  device.PreferredShaderSource(), pkg, &error) || pkg.stageBytes["cs"].empty())
    {
        LOG_WARNING("RVT depth feedback unavailable, using camera prediction. {}", error);
        return false;
    }
    m_Meta = std::move(pkg.meta);
    Rendering::ComputePipelineDesc desc{};
    desc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(pkg.stageBytes["cs"]));
    desc.DebugName = "RuntimeVirtualTexture.Feedback";
    if (!Rendering::MaterialHelper::ApplyShaderMetaToComputeDesc(
            device, m_Meta, desc, Rendering::MaterialBuilder::MergeMode::Auto, {true, 128},
            [this](uint32 set, Rendering::DescriptorSetLayoutDesc& layout)
            {
                if (set == 0u)
                    m_Layout = layout;
            }, &error))
    {
        LOG_WARNING("RVT feedback reflection failed. {}", error);
        return false;
    }
    m_Pipeline = device.InternComputePipeline(std::move(desc));
    m_Sampler = device.CreateSampler(Rendering::SamplerDesc::PointClamp("RuntimeVirtualTexture.Depth"));
    return m_Pipeline.IsValid() && m_Sampler.IsValid();
}

void RuntimeVirtualTextureDepthPipeline::Record(
    Rendering::IDevice& device, RG::RGFrame& frame, RG::RGTexture depth, const Rendering::CameraData& camera,
    const RuntimeVirtualTextureMapping& mapping, RuntimeVirtualTextureDepthFeedback& feedback,
    RuntimeVirtualTextureDepthFeedback::Stamp stamp)
{
    if (!depth.IsValid() || !Initialize(device))
        return;
    auto& ring = feedback.Ring;
    if (!ring.IsInitialized())
    {
        Rendering::BufferDesc buffer{};
        buffer.size = kSampleCount * sizeof(uint32);
        buffer.usage = static_cast<uint32>(Rendering::BufferUsage::Storage);
        buffer.memoryUsage = Rendering::BufferMemoryUsage::Readback;
        buffer.debugName = "RuntimeVirtualTexture.Requests";
        if (!ring.Init(&device, buffer, device.GetFramesInFlight() + ring.kSlotsPastFramesInFlight))
            return;
    }
    uint64_t reservation = 0;
    const auto handle = ring.ReserveWrite(frame, stamp, reservation);
    if (!handle.IsValid())
        return;
    const auto output = frame.ImportExternalBuffer("RuntimeVirtualTexture.Requests", handle, ring.SlotBytes());
    if (!output.IsValid())
        return;
    feedback.Requested = stamp;
    const auto& desc = mapping.Desc();
    const auto origin = desc.WorldMin - SectorToWorld(CameraRenderOriginSector(camera));
    const FeedbackPush push{Mathematics::Inverse(camera.viewProjRel), Mathematics::Vector4(origin, 0.0f),
                            Mathematics::Vector4(desc.WorldMax - desc.WorldMin, 0.0f),
                            {desc.PageCountX, desc.PageCountY, mapping.MipCount() - 1u,
                             static_cast<uint32>(desc.Projection)},
                            {desc.PageSize, camera.proj[3][2] >= 0.0f ? 1u : 0u, 0u, 0u}};
    frame.AddComputePass("RuntimeVirtualTexture.Feedback", Rendering::PassPhase::kWorldRender,
        [this, depth, output](RG::RGPassBuilder& pass)
        {
            pass.UsePipeline(m_Pipeline);
            pass.Read(depth, RG::RGTextureRead::Sampled);
            pass.Write(output, RG::RGBufferWrite::Storage);
            pass.PreventCulling();
        },
        [this, &device, &ring, depth, output, push, reservation](RG::RGContext& context)
        {
            const auto texture = context.GetTexture(depth);
            const auto buffer = context.GetBuffer(output);
            if (!context.Cmd || !texture.IsValid() || !buffer.IsValid() || device.GetTextureSampleCount(texture) > 1u)
                return;
            const auto pipeline = context.GetOrCreatePipelineVariant(m_Pipeline);
            if (!pipeline.IsValid())
                return;
            Rendering::DescriptorSetDesc desc{};
            desc.layout = m_Layout;
            desc.transient = true;
            desc.debugName = "RuntimeVirtualTexture.Feedback.Set0";
            const auto set = device.CreateDescriptorSet(desc);
            if (!set.IsValid())
                return;
            Rendering::NamedDescriptorWriter writer(&device, set, m_Meta, 0u);
            if (!writer.TryAddCombinedImageSampler("uDepth", texture, m_Sampler) ||
                !writer.TryAddStorageBuffer("Requests", buffer, 0u, ring.SlotBytes()))
                return;
            writer.Flush();
            context.Cmd->SetPipeline(pipeline);
            context.Cmd->SetPushConstants(push);
            context.Cmd->BindDescriptorSet(0u, set, pipeline);
            context.Cmd->Dispatch(kGroupsX, kGroupsY, 1u);
            ring.RecordResolve(context.Cmd, buffer);
            ring.MarkRecorded(buffer, reservation);
        });
}
} // namespace GameEngine::Engine::Renderer
