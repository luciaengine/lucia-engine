#include "Rendering/Core/RenderGraph/RGFrame.h"

#include "Logger/Logger.h"
#include "Rendering/Core/Pipeline/PipelineCache.h"
#include "Rendering/Core/Pipeline/PipelineManager.h"
#include "Rendering/Core/RenderDiagnostics.h"
#include "Rendering/Core/RenderGraph/RGRealize.h"

#include <algorithm>
#include <bit>
#include <cassert>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>

namespace GameEngine::Rendering::RenderGraph
{

// ── RGPassBuilder ───────────────────────────────────────────────────────────

namespace
{
RGAccess MapRead(RGTextureRead a)
{
    switch (a)
    {
        case RGTextureRead::Sampled: return RGAccess::Sampled;
        case RGTextureRead::SampledCompute: return RGAccess::SampledCompute;
        case RGTextureRead::SampledMesh: return RGAccess::SampledMesh;
        case RGTextureRead::SampledVertex: return RGAccess::SampledVertex;
        case RGTextureRead::Storage: return RGAccess::StorageRead;
        case RGTextureRead::CopySrc: return RGAccess::CopySrc;
        case RGTextureRead::ShadingRateImage: return RGAccess::ShadingRateImage;
    }
    return RGAccess::Sampled;
}
RGAccess MapRead(RGBufferRead a)
{
    switch (a)
    {
        case RGBufferRead::Storage: return RGAccess::StorageRead;
        case RGBufferRead::MeshStorage: return RGAccess::MeshStorageRead;
        case RGBufferRead::Uniform: return RGAccess::UniformRead;
        case RGBufferRead::Indirect: return RGAccess::IndirectRead;
        case RGBufferRead::Index: return RGAccess::IndexRead;
        case RGBufferRead::Vertex: return RGAccess::VertexRead;
        case RGBufferRead::CopySrc: return RGAccess::CopySrc;
    }
    return RGAccess::StorageRead;
}
RGAccess MapWrite(RGTextureWrite a)
{
    return a == RGTextureWrite::CopyDst ? RGAccess::CopyDst : RGAccess::StorageWrite;
}
RGAccess MapWrite(RGBufferWrite a)
{
    if (a == RGBufferWrite::MeshStorage) return RGAccess::MeshStorageWrite;
    return a == RGBufferWrite::CopyDst ? RGAccess::CopyDst : RGAccess::StorageWrite;
}

// Transfer usage a transient's physical must carry, indexed by resource id.
//
// A transient is realized AFTER Compile, so the pass that copies it has already
// declared CopySrc/CopyDst — the same declaration the barrier generator turns
// into a TransferSrc/TransferDst layout transition. Deriving the usage bit from
// it means the fact lives in ONE place: an author cannot declare the copy and
// forget the bit, and a texture nothing copies never claims transfer usage.
// Culled passes are skipped: their copy is never recorded, so it requires nothing.
// The caller owns usageOf, so its capacity stays from frame to frame.
void CollectTransferUsage(const RGGraph& graph, std::vector<uint32_t>& usageOf)
{
    usageOf.assign(graph.ResourceCount(), 0u);
    for (const RGAccessRecord& a : graph.Accesses())
    {
        if (a.Access != RGAccess::CopySrc && a.Access != RGAccess::CopyDst)
            continue;
        if (graph.CullReason(a.Pass) != RGCullReason::NotCulled)
            continue;
        usageOf[a.Resource] |= static_cast<uint32_t>(a.Access == RGAccess::CopySrc
                                                         ? TextureUsage::TransferSrc
                                                         : TextureUsage::TransferDst);
    }
}
} // namespace

void RGPassBuilder::Read(RGTexture t, RGTextureRead access, RGRange range)
{
    assert(t.IsValid());
    m_Frame->m_Graph.Read(m_Pass, t.Id, MapRead(access), range);
}

void RGPassBuilder::Read(RGBuffer b, RGBufferRead access)
{
    assert(b.IsValid());
    m_Frame->m_Graph.Read(m_Pass, b.Id, MapRead(access));
}

void RGPassBuilder::Write(RGTexture t, RGTextureWrite access, RGRange range)
{
    assert(t.IsValid());
    m_Frame->m_Graph.Write(m_Pass, t.Id, MapWrite(access), range);
}

void RGPassBuilder::Write(RGBuffer b, RGBufferWrite access)
{
    assert(b.IsValid());
    m_Frame->m_Graph.Write(m_Pass, b.Id, MapWrite(access));
}

void RGPassBuilder::Read(RGAccelerationStructure as)
{
    assert(as.IsValid());
    m_Frame->m_Graph.Read(m_Pass, as.Id, RGAccess::AccelerationStructureRead);
}

void RGPassBuilder::Write(RGAccelerationStructure as)
{
    assert(as.IsValid());
    m_Frame->m_Graph.Write(m_Pass, as.Id, RGAccess::AccelerationStructureBuild);
}

namespace
{
// Always-on (a release OOB slot would corrupt RenderPassDesc/format-key arrays
// downstream; declaration is a cold path — loud, survivable data error).
bool ValidColorSlot(uint32_t slot, const char* what)
{
    if (slot < kMaxColorAttachments)
        return true;
    Logger::Log::Error("[RenderGraph] {}: color attachment slot {} out of range (max {}) — attachment ignored",
                       what, slot, kMaxColorAttachments - 1);
    return false;
}

// Always-on, like ValidColorSlot: the creator states an image's usage, and the graph cannot add an
// attachment bit to an image that exists. An outside import has no usage the graph knows, and passes.
bool HasAttachmentUsage(const RGGraph& graph, RGPassId pass, RGResourceId texture, TextureUsage required)
{
    const RGResourceDesc& desc = graph.ResourceDesc(texture);
    if (desc.UsageNotStated || (desc.Usage & static_cast<uint32_t>(required)) != 0u)
        return true;
    const bool color = required == TextureUsage::RenderTarget;
    const char* name = graph.ResourceName(texture);
    Logger::Log::Error("[RenderGraph] pass '{}' attaches '{}' as a {} target, but '{}' has no {} usage. Create or "
                       "import '{}' with TextureUsage::{} (\"{}\" in a render pipeline's usage list), or attach an "
                       "image that states it. The pass is not declared",
                       graph.PassName(pass), name, color ? "color" : "depth", name,
                       color ? "render-target" : "depth-stencil", name, color ? "RenderTarget" : "DepthStencil",
                       color ? "RenderTarget" : "DepthStencil");
    return false;
}

// RGStoreOp::None is "preserve, write nothing" — the recorded op for a
// read-only attach, never a caller's choice on an attachment the pass WRITES.
// Asked for on a written attachment it is a content-destroying lie: the backend
// emits VK_ATTACHMENT_STORE_OP_NONE, whose contract holds only "as long as no
// values are written to the attachment during the render pass", so the whole
// attachment's contents become undefined.
constexpr const char* kStoreNoneOnWrittenAttachment =
    "RenderGraph: RGStoreOp::None is only valid on a read-only attach — on a written "
    "attachment it leaves the contents undefined";

// The mirror of the above on the read-only side. A read-only attach records
// RGStoreOp::None whatever the caller spelled, so Store (the default, and what a
// shared ops struct carries for its ReadWrite arm) is harmless. DontCare is not:
// it is the one op whose meaning the override REVERSES, and a caller who asks
// for it believes the depth is being discarded while the graph preserves it.
constexpr const char* kStoreDontCareOnReadOnlyAttachment =
    "RenderGraph: a read-only depth attach preserves the contents — RGStoreOp::DontCare "
    "there asks to discard depth the pass is only reading";
constexpr const char* kWritesEveryPixelLoads =
    "RenderGraph: an attach that writes every pixel loads nothing; set RGLoadOp::Clear or DontCare, or "
    "clear WritesEveryPixel";
} // namespace

void RGPassBuilder::AttachColor(uint32_t slot, RGTexture t, const RGAttachmentOps& ops, RGRange range)
{
    assert(t.IsValid());
    assert(ops.Store != RGStoreOp::None && kStoreNoneOnWrittenAttachment);
    if (!ValidColorSlot(slot, "AttachColor") ||
        !AcceptsAttachment(t.Id, TextureUsage::RenderTarget))
        return;
    // LoadOp::Load CONSUMES prior contents (blend source / partial overwrite):
    // derive the read so the producer survives cull and the consumer scope
    // carries ColorRead (visibility — not just availability — of the write).
    if (ops.Load == RGLoadOp::Load)
        m_Frame->m_Graph.Read(m_Pass, t.Id, RGAccess::ColorLoad, range);
    assert((!ops.WritesEveryPixel || ops.Load != RGLoadOp::Load) && kWritesEveryPixelLoads);
    if (ops.WritesEveryPixel)
        m_Frame->m_Graph.WriteEveryPixel(m_Pass, t.Id);
    else
        m_Frame->m_Graph.Write(m_Pass, t.Id, RGAccess::ColorAttachment, range);
    m_Frame->m_Attachments.push_back(
        RGAttachmentRec{m_Pass, slot, t.Id, kInvalidId, ops, /*IsDepth=*/false, /*ReadOnly=*/false, range});
}

void RGPassBuilder::AttachColorResolve(uint32_t slot, RGTexture msaa, RGTexture resolve,
                                       const RGAttachmentOps& ops)
{
    assert(msaa.IsValid() && resolve.IsValid());
    assert(ops.Store != RGStoreOp::None && kStoreNoneOnWrittenAttachment);
    if (!ValidColorSlot(slot, "AttachColorResolve") ||
        !AcceptsAttachment(msaa.Id, TextureUsage::RenderTarget) ||
        !AcceptsAttachment(resolve.Id, TextureUsage::RenderTarget))
        return;
    if (ops.Load == RGLoadOp::Load)
        m_Frame->m_Graph.Read(m_Pass, msaa.Id, RGAccess::ColorLoad); // load applies to the MSAA target
    m_Frame->m_Graph.Write(m_Pass, msaa.Id, RGAccess::ColorAttachment);
    m_Frame->m_Graph.Write(m_Pass, resolve.Id, RGAccess::ColorAttachment);
    m_Frame->m_Attachments.push_back(RGAttachmentRec{m_Pass, slot, msaa.Id, resolve.Id, ops,
                                                     /*IsDepth=*/false, /*ReadOnly=*/false,
                                                     RGRange::All()});
}

void RGPassBuilder::AttachDepth(RGTexture t, const RGAttachmentOps& ops, RGDepthAccess access,
                                RGRange range)
{
    assert(t.IsValid());
    if (!AcceptsAttachment(t.Id, TextureUsage::DepthStencil))
        return;
    const bool readOnly = access == RGDepthAccess::ReadOnly;
    RGAttachmentOps recorded = ops;
    if (readOnly)
    {
        assert(ops.Store != RGStoreOp::DontCare && kStoreDontCareOnReadOnlyAttachment);
        m_Frame->m_Graph.Read(m_Pass, t.Id, RGAccess::DepthRead, range);
        // The declared access is the truth the barriers are derived from: this
        // pass reads depth, so the render pass must write none. A store op is a
        // DEPTH_STENCIL_ATTACHMENT_WRITE at LATE_FRAGMENT_TESTS the graph never
        // recorded, and the next writer's barrier — built from a read-only
        // producer scope — would not make it available (WAW). DontCare would
        // instead discard depth a later pass still samples.
        recorded.Store = RGStoreOp::None;
    }
    else
    {
        assert(ops.Store != RGStoreOp::None && kStoreNoneOnWrittenAttachment);
        // Loaded depth (depth-test against a prepass) is a READ of the prior
        // contents too — keeps the prepass live (a Load+write attach of a
        // never-sampled intermediate would otherwise cull its producer) and
        // puts DepthRead in the consumer scope. Same (resource, range) merges
        // into one combined access (DepthRead|DepthWrite, attachment layout).
        if (ops.Load == RGLoadOp::Load)
            m_Frame->m_Graph.Read(m_Pass, t.Id, RGAccess::DepthRead, range);
        m_Frame->m_Graph.Write(m_Pass, t.Id, RGAccess::DepthWrite, range);
    }
    m_Frame->m_Attachments.push_back(
        RGAttachmentRec{m_Pass, 0, t.Id, kInvalidId, recorded, /*IsDepth=*/true, readOnly, range});
}

void RGPassBuilder::AttachDepthResolve(RGTexture msaa, RGTexture resolve, const RGAttachmentOps& ops)
{
    assert(msaa.IsValid() && resolve.IsValid());
    assert(ops.Store != RGStoreOp::None && kStoreNoneOnWrittenAttachment);
    if (!AcceptsAttachment(msaa.Id, TextureUsage::DepthStencil) ||
        !AcceptsAttachment(resolve.Id, TextureUsage::DepthStencil))
        return;
    if (ops.Load == RGLoadOp::Load)
        m_Frame->m_Graph.Read(m_Pass, msaa.Id, RGAccess::DepthRead);
    m_Frame->m_Graph.Write(m_Pass, msaa.Id, RGAccess::DepthWrite);
    m_Frame->m_Graph.Write(m_Pass, resolve.Id, RGAccess::DepthWrite); // resolve store
    m_Frame->m_Attachments.push_back(RGAttachmentRec{m_Pass, 0, msaa.Id, resolve.Id, ops,
                                                     /*IsDepth=*/true, /*ReadOnly=*/false,
                                                     RGRange::All()});
}

void RGPassBuilder::AttachShadingRateImage(RGTexture rateImage, uint32_t texelWidth, uint32_t texelHeight)
{
    assert(rateImage.IsValid());
    if (!AcceptsAttachment(rateImage.Id, TextureUsage::ShadingRateImage))
        return;
    m_Frame->m_Graph.Read(m_Pass, rateImage.Id, RGAccess::ShadingRateImage);
    if (m_Frame->m_PassVrs.size() <= m_Pass)
        m_Frame->m_PassVrs.resize(m_Pass + 1);
    m_Frame->m_PassVrs[m_Pass].RateImage = rateImage.Id;
    m_Frame->m_PassVrs[m_Pass].TexelWidth = texelWidth;
    m_Frame->m_PassVrs[m_Pass].TexelHeight = texelHeight;
}

void RGPassBuilder::SetRasterizationRateMap(const IRasterizationRateMap* rateMap)
{
    if (m_Frame->m_PassVrs.size() <= m_Pass)
        m_Frame->m_PassVrs.resize(m_Pass + 1);
    m_Frame->m_PassVrs[m_Pass].RateMap = rateMap;
}

void RGPassBuilder::PreventCulling()
{
    m_Frame->m_Graph.PreventCulling(m_Pass);
}

void RGPassBuilder::RecordInSecondary()
{
    m_Frame->MarkRecordSecondary(m_Pass);
}

bool RGPassBuilder::AcceptsAttachment(RGResourceId texture, TextureUsage required)
{
    if (HasAttachmentUsage(m_Frame->m_Graph, m_Pass, texture, required))
        return true;
    m_Frame->m_DeclaringPassRefused = true;
    return false;
}

void RGFrame::DiscardRefusedPass(RGPassId pass)
{
    m_Graph.DiscardPassDeclarations(pass);
    std::erase_if(m_Attachments, [pass](const RGAttachmentRec& a) { return a.Pass == pass; });
    if (pass < m_PassVrs.size())
        m_PassVrs[pass] = {};
}

// ── RGContext ───────────────────────────────────────────────────────────────

void RGPassBuilder::UsePipeline(GraphicsPipelineId pipeline)
{
    auto& preparation = m_Frame->m_Prepare[m_Pass];
    if (preparation.RequiredCount == 0)
        preparation.RequiredFirst = static_cast<uint32_t>(m_Frame->m_RequiredPipelines.size());
    m_Frame->m_RequiredPipelines.push_back({pipeline, {}});
    ++preparation.RequiredCount;
}

void RGPassBuilder::UsePipeline(ComputePipelineId pipeline)
{
    auto& preparation = m_Frame->m_Prepare[m_Pass];
    if (preparation.RequiredCount == 0)
        preparation.RequiredFirst = static_cast<uint32_t>(m_Frame->m_RequiredPipelines.size());
    m_Frame->m_RequiredPipelines.push_back({{}, pipeline});
    ++preparation.RequiredCount;
}

TextureHandle RGContext::GetTexture(RGTexture t) const
{
    return TextureHandle(m_Frame->PhysicalOf(t.Id));
}

BufferHandle RGContext::GetBuffer(RGBuffer b) const
{
    return BufferHandle(m_Frame->PhysicalOf(b.Id));
}

IDevice* RGContext::GetDevice() const
{
    return m_Frame->m_Device;
}

TextureViewHandle RGContext::GetOrCreatePooledMipView(RGTexture t, uint32_t mip, uint32_t layer) const
{
    if (!m_Frame || !m_Frame->m_PersistentPool || !t.IsValid())
        return {};
    const TextureViewHandle view =
        m_Frame->m_PersistentPool->GetOrCreateMipView(TextureHandle(m_Frame->PhysicalOf(t.Id)), mip, layer);
    // A named layer must be of a pooled array the pass declares: on a healthy device, no view means a texture
    // outside the pool, or a mip and a layer that are swapped. A lost device makes no view.
    assert((layer == RGResourcePool::kEveryLayer || view.IsValid() ||
            (m_Frame->m_Device && m_Frame->m_Device->GetDeviceHealth() != DeviceHealth::Healthy)) &&
           "no view of this mip and layer");
    return view;
}

PipelineFormatKey DeriveFormatKey(const RGAttachmentKeyInput* atts, uint32_t count,
                                  TextureFormat swapchainFallback)
{
    PipelineFormatKey fk{};
    uint32_t samples = 0;
    for (uint32_t i = 0; i < count; ++i)
    {
        const RGAttachmentKeyInput& a = atts[i];
        if (a.IsDepth)
        {
            fk.DepthFormat = a.Format;
        }
        else
        {
            if (a.Slot >= PipelineFormatKey::kMaxColors)
                continue; // release-safe clamp (declaration already rejected + logged)
            fk.ColorFormats[a.Slot] = a.Format;
            if (fk.ColorCount < a.Slot + 1)
                fk.ColorCount = static_cast<uint8_t>(a.Slot + 1);
        }
        if (samples == 0 && a.SampleCount > 1)
            samples = a.SampleCount;
    }
    // StencilFormat stays value-zero: it participates in the cache-key hash and
    // every existing key was built without it.
    fk.RasterizationSamples = static_cast<uint8_t>(samples == 0 ? 1u : samples);
    // Attachment-less pass: fall back to the swapchain format — ONLY when the
    // pass binds nothing at all (a depth-only pass must keep ColorCount == 0).
    if (count == 0 && fk.ColorCount == 0 && fk.DepthFormat == TextureFormat{} &&
        swapchainFallback != TextureFormat{})
    {
        fk.ColorFormats[0] = swapchainFallback;
        fk.ColorCount = 1;
    }
    return fk;
}

PipelineFormatKey RGContext::BuildCurrentFormatKey() const
{
    if (!m_KeyDirty)
        return m_CachedKey;

    // The descriptor holds the format. Keys on the MSAA target (rec.Tex); the
    // resolve target is not part of the key.
    RGAttachmentKeyInput inputs[kMaxColorAttachments + 1];
    uint32_t count = 0;
    for (uint32_t i = m_AttFirst; i < m_AttFirst + m_AttCount; ++i)
    {
        const RGAttachmentRec& rec = m_Frame->m_Attachments[i];
        if (count >= kMaxColorAttachments + 1)
        {
            assert(false && "RenderGraph: more attachment records than attachable slots in one pass");
            break;
        }
        const RGResourceDesc& rd = m_Frame->m_Graph.ResourceDesc(rec.Tex);
        const TextureFormat format = static_cast<TextureFormat>(rd.Format);
        inputs[count++] = RGAttachmentKeyInput{rec.Slot, rec.IsDepth, format, rd.SampleCount};
    }
    const TextureFormat sw = m_Frame->m_Device ? m_Frame->m_Device->GetSwapchainTextureFormat()
                                               : TextureFormat{};
    m_CachedKey = DeriveFormatKey(inputs, count, sw);
    m_KeyDirty = false;
    return m_CachedKey;
}

bool RGPrepareContext::UseDepthTarget(RGTexture depth, uint32_t expectedSamples)
{
    constexpr uint32_t kMaxSamples = 64;
    if (!m_Context.m_Frame || !depth.IsValid() || !std::has_single_bit(expectedSamples) ||
        expectedSamples > kMaxSamples)
        return false;
    const auto& graph = m_Context.m_Frame->Graph();
    if (m_Context.m_Pass >= graph.PassCount() || graph.PassQueue(m_Context.m_Pass) != RGQueue::Graphics ||
        depth.Id >= graph.ResourceCount())
        return false;
    const auto& descriptor = graph.ResourceDesc(depth.Id);
    if (descriptor.Kind != RGResourceKind::Texture || descriptor.SampleCount != expectedSamples)
        return false;
    const auto physical = m_Context.GetTexture(depth);
    auto* device = m_Context.GetDevice();
    if (!physical.IsValid() || !device)
        return false;
    TextureFormat format = static_cast<TextureFormat>(descriptor.Format);
    if (format == TextureFormat{})
        format = device->GetTextureFormat(physical);
    if (!IsDepthFormat(format))
        return false;
    const RGAttachmentKeyInput attachment{0u, true, format, expectedSamples};
    m_Context.m_CachedKey = DeriveFormatKey(&attachment, 1u, TextureFormat{});
    m_Context.m_KeyDirty = false;
    return true;
}

uint32_t RGContext::GetCurrentSampleCount() const
{
    return BuildCurrentFormatKey().RasterizationSamples;
}

GraphicsPipelineId RGContext::ResolveGraphicsPipelineId(GraphicsPipelineId id) const
{
    if (!m_Frame->m_Device || !id.IsValid())
        return {};
    if (m_Pass < m_Frame->m_GraphicsSpecializations.size())
    {
        if (const auto& values = m_Frame->m_GraphicsSpecializations[m_Pass])
            return m_Frame->m_Device->GetMutablePipelineCache().SpecializeGraphicsPipeline(id, *values);
    }
    return id;
}

PipelineHandle RGContext::GetOrCreatePipelineVariant(GraphicsPipelineId id) const
{
    if (!m_Frame->m_Device || !id.IsValid())
        return {};
    if (m_Frame->m_Graph.PassQueue(m_Pass) != RGQueue::Graphics)
    {
        // Runtime guard, not just an assert: a release misuse would mint a
        // junk swapchain-keyed variant into the device-owned persistent cache.
        Logger::Log::Error("[RenderGraph] graphics pipeline variant requested from non-graphics pass '{}'",
                           m_Frame->m_Graph.PassName(m_Pass));
        return {};
    }
    id = ResolveGraphicsPipelineId(id);
    const PipelineHandle h =
        m_Frame->m_Device->GetOrCreateGraphicsPipeline(id, BuildCurrentFormatKey());
    // The concrete cache can hand back a handle whose pipeline slot is gone
    // (a pipeline-change sweep destroys handles the cache still references).
    // A dead handle would make SetPipeline silently skip and the next Draw
    // abort; skip the draw with a diagnosable error instead. The probe MUST
    // be the device's VIRTUAL IsPipelineAlive — the handle managers are
    // header-inline singletons, so a statically double-linked module sees a
    // second empty table and a direct IsValidPipeline always says dead.
    if (h.IsValid() && !m_Frame->m_Device->IsPipelineAlive(h))
    {
        Logger::Log::Error(
            "[RenderGraph] pipeline variant cache returned a DEAD handle (id {}, pass '{}') — "
            "skipping this pass's draw",
            id.Value, m_Frame->m_Graph.PassName(m_Pass));
        return {};
    }
    return h;
}

PipelineHandle RGContext::GetOrCreatePipelineVariant(ComputePipelineId id) const
{
    if (!m_Frame->m_Device || !id.IsValid())
        return {};
    const PipelineHandle h = m_Frame->m_Device->GetOrCreateComputePipeline(id);
    if (h.IsValid() && !m_Frame->m_Device->IsPipelineAlive(h))
    {
        Logger::Log::Error(
            "[RenderGraph] compute pipeline variant cache returned a DEAD handle (id {}, pass '{}') — "
            "skipping this pass's dispatch",
            id.Value, m_Frame->m_Graph.PassName(m_Pass));
        return {};
    }
    return h;
}

void RGContext::SetPipelineAuto(GraphicsPipelineId id) const
{
    const PipelineHandle h = GetOrCreatePipelineVariant(id);
    if (!h.IsValid())
    {
        Logger::Log::Error("[RenderGraph] SetPipelineAuto: no variant for graphics pipeline id {} in pass '{}'",
                           id.Value, m_Frame->m_Graph.PassName(m_Pass));
        return;
    }
    Cmd->SetPipeline(h);
}

void RGContext::SetPipelineAuto(ComputePipelineId id) const
{
    const PipelineHandle h = GetOrCreatePipelineVariant(id);
    if (!h.IsValid())
    {
        Logger::Log::Error("[RenderGraph] SetPipelineAuto: no variant for compute pipeline id {} in pass '{}'",
                           id.Value, m_Frame->m_Graph.PassName(m_Pass));
        return;
    }
    Cmd->SetPipeline(h);
}

// ── RGFrame ─────────────────────────────────────────────────────────────────

RGFrame::RGFrame(IDevice* device, RGResourcePool* persistentPool, RGTransientPool* transientPool,
                 RGUploadRing* uploadRing)
    : m_Device(device), m_PersistentPool(persistentPool), m_TransientPool(transientPool),
      m_UploadRing(uploadRing)
{
}

namespace
{
// Shared scan for the two kind-checked name lookups. Returns kInvalidId when no
// resource of `kind` carries `name`.
RGResourceId FindResourceOfKind(const RGGraph& graph, const char* name, RGResourceKind kind)
{
    if (!name || name[0] == '\0')
        return kInvalidId;
    const size_t count = graph.ResourceCount();
    for (RGResourceId id = 0; id < count; ++id)
    {
        const RGResourceDesc& desc = graph.ResourceDesc(id);
        if (desc.Kind != kind || !desc.Name)
            continue;
        if (std::strcmp(desc.Name, name) == 0)
            return id;
    }
    return kInvalidId;
}
} // namespace

RGTexture RGFrame::FindTexture(const char* name) const
{
    return RGTexture{FindResourceOfKind(m_Graph, name, RGResourceKind::Texture)};
}

RGBuffer RGFrame::FindBuffer(const char* name) const
{
    return RGBuffer{FindResourceOfKind(m_Graph, name, RGResourceKind::Buffer)};
}

uint64_t RGFrame::MissingPhysical(RGResourceId id) const
{
    assert(false && "resource has no physical (culled, a transient before Execute's "
                    "realization, or a stale id)");
    const char* name = id < m_Graph.ResourceCount() ? m_Graph.ResourceDesc(id).Name : nullptr;
    Logger::Log::Error(
        "[RenderGraph] PhysicalOf({}) '{}': no realized physical — the resource was culled, is a transient "
        "queried before Execute realizes it, or the id is stale; returning a null handle",
        id, name ? name : "<unnamed>");
    return 0;
}

void RGFrame::BeginFrame(uint64_t frameIndex)
{
    // Q6 slice 4 (§8-completion): an in-place device rebuild freed this frame's
    // cross-frame GPU state — the command pools our cached command lists hold
    // buffers + owners from, and every texture/buffer in the persistent pool
    // (GetOrCreateTexture would otherwise hand back a dead handle on a desc match,
    // producing the world pass's null-imageView depth attachment + sample-count
    // mismatch color targets that abort the first resumed frame). Drop both caches on
    // a rebuild-generation change so fresh resources bind to the rebuilt device: the
    // VulkanCommandList destructor detects the stale generation and touches nothing
    // dead (no UAF); the pool forgets its handles WITHOUT destroy (no double-free).
    const uint64_t rebuildGen = m_Device ? m_Device->GetDeviceRebuildGeneration() : 0;
    if (m_DeviceRebuildGen != rebuildGen)
    {
        for (auto& cl : m_CmdLists)
            cl.reset();
        if (m_PersistentPool)
            m_PersistentPool->DropAllAfterDeviceRebuild();
        if (m_TransientPool)
            m_TransientPool->DropAllAfterDeviceRebuild();
        // The per-frame upload ring's slots are persistently mapped; the rebuild
        // freed their buffers and unmapped the base pointers while AllocUpload still
        // reports Valid(). Re-create them here or the first resumed frame's
        // ScheduleHzbCullPass (and every other AllocUpload write) is a use-after-free.
        if (m_UploadRing)
            m_UploadRing->ReprovisionAfterDeviceRebuild();
        // The per-queue timeline semaphores died with the device too — forget them
        // (handle-forget only; the teardown already destroyed the VkSemaphores) so
        // EnsureTimeline recreates them on the rebuilt device at the next submit.
        // Left stale, every post-rebuild SubmissionToken() names a semaphore the
        // device no longer knows: QueryGpuSyncToken can never answer Complete, so
        // every readback ticket/ring pending stamped with it polls forever, and
        // QueueSubmit silently downgrades off the submit2 path.
        for (uint32_t q = 0; q < kQueueCount; ++q)
        {
            m_QueueTimelines[q] = {};
            m_TimelineCreated[q] = false;
            m_LastSignaled[q] = 0;
        }
        m_ExportTimeline = {};
        m_ExportSignalValue = 0;
        m_Graph.ResetCrossFrameAccesses();
        m_DeviceRebuildGen = rebuildGen;
    }

    // Resolve the returning device slot's pass timings FIRST (contract: the
    // caller has already run IDevice::BeginFrame; the slot's GPU work is then
    // complete and its timestamps cached). Must precede the graph reset.
    ResolveProfiling();

    m_FrameIndex = frameIndex;
    ResetRecording();
    m_Stats = FrameStats{};
    m_UploadRing->BeginFrame(frameIndex);
}

void RGFrame::DiscardRecordedPasses()
{
    // A subsequent BeginFrame may have cleared declarations while the previous
    // submission still uses node-owned resources. Retirement must join it too.
    WaitForPendingWork();
    if (m_Graph.PassCount() == 0 && m_Graph.Arena().GetMarker().DestructorCount == 0 &&
        m_ExecutionLifetimes.empty() && m_SubmissionAttempts.empty())
        return;
    ResetRecording();
}

bool RGFrame::RequireExecutionLifetime(std::weak_ptr<const void> lifetime)
{
    bool duplicate = false;
    bool admitted = !lifetime.expired();
    for (const auto& existing : m_ExecutionLifetimes)
    {
        admitted &= !existing.expired();
        duplicate |= !existing.owner_before(lifetime) && !lifetime.owner_before(existing);
    }
    if (!duplicate)
        m_ExecutionLifetimes.push_back(std::move(lifetime));
    return admitted;
}

void RGFrame::SetGraphicsPipelineSpecialization(
    RGPass pass, std::shared_ptr<const SpecializationConstants> values)
{
    if (!pass.IsValid() || pass.Id >= m_Graph.PassCount())
        return;
    if (m_GraphicsSpecializations.size() <= pass.Id)
        m_GraphicsSpecializations.resize(pass.Id + 1);
    m_GraphicsSpecializations[pass.Id] = std::move(values);
}

void RGFrame::ResetRecording()
{
    m_Graph.BeginFrame(); // resets the arena → runs last frame's exec-lambda dtors
    m_ExecutionLifetimes.clear();
    m_SubmissionAttempts.clear();
    m_Exec.clear();
    m_Prepare.clear();
    m_OnSubmitted.clear();
    m_RequiredPipelines.clear();
    m_PassRecordSecondary.clear();
    m_GraphicsSpecializations.clear();
    // m_Secondary is retired to the device at the end of the prior RecordAndSubmit;
    // clearing here just releases the now-empty unique_ptr slots.
    m_Secondary.clear();
    m_PendingTex.clear();
    m_PendingBuf.clear();
    m_Imports.clear();
    m_ZeroInitBufferIds.clear();
    m_InitializedTextureIds.clear();
    m_ContentKeySlots.clear();
    m_RequiredTransferUsage.clear();
    m_ExternalSubmissionWaits.clear();
    m_ExportPassCount = 0;
    m_ExportedWork = {};
    m_OrderedGraphicsWait = {};
    m_Attachments.clear();
    m_PassVrs.clear();
    m_Physical.assign(m_Physical.size(), 0);
    m_HasPhysical.assign(m_HasPhysical.size(), 0);
    m_Backbuffer = {};
}

RGTexture RGFrame::CreateTexture(const char* name, const TextureDesc& desc)
{
    RGResourceDesc rd;
    rd.Kind = RGResourceKind::Texture;
    rd.Width = desc.width;
    rd.Height = desc.height;
    rd.MipLevels = desc.mipLevels;
    rd.ArrayLayers = desc.arrayLayers;
    rd.Format = desc.format;
    rd.SampleCount = desc.sampleCount;
    rd.Usage = desc.usage;
    // Mirror the descriptor claim exactly as ImportPersistentTexture does: the
    // transient pool realizes the physical FROM this desc, so its sampled
    // descriptors will claim GENERAL — without the mirror the graph would
    // transition sampled reads to ShaderReadOnly against that claim
    // (VUID-09600), a representable-invalid state.
    rd.SampledInGeneralLayout = desc.sampledInGeneralLayout;
    rd.Name = name;
    const RGResourceId id = m_Graph.CreateResource(rd);
    // The device creates the texture after cull, when the caller's name text can be gone.
    PendingTex& pending = m_PendingTex.emplace_back(PendingTex{id, desc}); // realized after cull
    pending.Desc.debugName = m_Graph.CopyName(desc.debugName);
    return RGTexture{id};
}

RGBuffer RGFrame::CreateBuffer(const char* name, const BufferDesc& desc)
{
    RGResourceDesc rd;
    rd.Kind = RGResourceKind::Buffer;
    rd.SizeBytes = desc.size;
    rd.Name = name;
    const RGResourceId id = m_Graph.CreateResource(rd);
    // The device creates the buffer after cull, when the caller's name text can be gone.
    PendingBuf& pending = m_PendingBuf.emplace_back(PendingBuf{id, desc});
    pending.Desc.debugName = m_Graph.CopyName(desc.debugName);
    return RGBuffer{id};
}

RGTexture RGFrame::ImportPersistentTexture(const char* name, const TextureDesc& desc,
                                           bool* outNeedsFreshInit)
{
    const TextureHandle handle =
        m_PersistentPool->GetOrCreateTexture(name, desc, m_FrameIndex, outNeedsFreshInit);
    // Same-frame dedup: a producer and a consumer both importing one pool name
    // (the shadow-array cascade arm + the world pass) must share one resource
    // id — two ids over one physical would be two independent hazard states.
    if (const ImportRec* existing = FindImport(static_cast<uint64_t>(handle), RGResourceKind::Texture))
    {
#ifndef NDEBUG
        if (!existing->PoolBacked)
            Logger::Log::Warning("[RenderGraph] ImportPersistentTexture('{}'): physical already imported "
                                 "externally as '{}' — pool state write-back will not run this frame",
                                 name, m_Graph.ResourceName(existing->Id));
#endif
        return RGTexture{existing->Id};
    }
    // Read the state AFTER GetOrCreate: a desc-change realloc resets it to
    // Undefined, which is exactly the truth for the fresh physical.
    const ResourceState state = m_PersistentPool->GetState(name);

    RGResourceDesc rd;
    rd.Kind = RGResourceKind::Texture;
    rd.Width = desc.width;
    rd.Height = desc.height;
    rd.MipLevels = desc.mipLevels;
    rd.ArrayLayers = desc.arrayLayers;
    rd.Format = desc.format;
    rd.SampleCount = desc.sampleCount;
    rd.Usage = desc.usage;
    rd.SampledInGeneralLayout = desc.sampledInGeneralLayout;
    rd.Name = name;
    const RGResourceId id = m_Graph.CreateResource(rd);
    m_Graph.MarkImported(id, ToImageLayout(state));
    SetPhysical(id, static_cast<uint64_t>(handle));
    m_Imports.push_back(ImportRec{id, RGResourceKind::Texture, /*PoolBacked=*/true});
    return RGTexture{id};
}

void RGFrame::MarkPersistentTextureInitialized(RGTexture t)
{
    if (t.IsValid())
        m_InitializedTextureIds.push_back(t.Id);
}

bool RGFrame::IsPersistentBufferImport(RGResourceId id) const
{
    for (const ImportRec& import : m_Imports)
        if (import.Id == id && import.Kind == RGResourceKind::Buffer)
            return import.PoolBacked;
    return false;
}

uint64_t RGFrame::PersistentBufferContentKey(RGBuffer b) const
{
    if (!b.IsValid() || !IsPersistentBufferImport(b.Id))
        return 0;
    return m_PersistentPool->GetBufferContentKey(m_Graph.ResourceName(b.Id));
}

void RGPassBuilder::CommitsContentKey(RGBuffer b)
{
    bool written = false;
    for (const RGAccessRecord& access : m_Frame->m_Graph.Accesses())
        written = written || (b.IsValid() && access.Pass == m_Pass && access.Resource == b.Id && IsWrite(access.Access));
    const bool pooled = b.IsValid() && m_Frame->IsPersistentBufferImport(b.Id);
    assert(written && pooled && "CommitsContentKey: the pass must write the buffer, and the buffer must be a pool import");
    if (!written || !pooled)
        return;
    m_Frame->m_ContentKeySlots.push_back({m_Pass, b.Id, 0, false});
}

void RGContext::CommitContentKey(RGBuffer b, uint64_t key) const
{
    for (RGFrame::ContentKeySlot& slot : m_Frame->m_ContentKeySlots)
    {
        if (slot.Pass == m_Pass && slot.Buffer == b.Id)
        {
            slot.Key = key;
            slot.Committed = true;
            return;
        }
    }
    assert(false && "CommitContentKey: the pass reserved no commit of this buffer (RGPassBuilder::CommitsContentKey)");
}

void RGFrame::RequireTransferUsage(RGTexture t, TextureUsage usage)
{
    assert(t.IsValid());
    // Transfer bits only: any other usage is the importer's own declaration,
    // and rewriting a pooled desc's identity from outside it would be drift
    // in the other direction.
    assert((static_cast<uint32_t>(usage) & ~(static_cast<uint32_t>(TextureUsage::TransferSrc) |
                                             static_cast<uint32_t>(TextureUsage::TransferDst))) == 0 &&
           "RequireTransferUsage takes TransferSrc/TransferDst only");
    m_RequiredTransferUsage.push_back({t.Id, static_cast<uint32_t>(usage)});
}

RGBuffer RGFrame::ImportPersistentBuffer(const char* name, const BufferDesc& desc,
                                         bool* outNeedsZeroInit)
{
    const BufferHandle handle =
        m_PersistentPool->GetOrCreateBuffer(name, desc, m_FrameIndex, outNeedsZeroInit);
    if (!handle.IsValid())
        return {};
    if (const ImportRec* existing = FindImport(static_cast<uint64_t>(handle), RGResourceKind::Buffer))
    {
#ifndef NDEBUG
        if (!existing->PoolBacked)
            Logger::Log::Warning("[RenderGraph] ImportPersistentBuffer('{}'): physical already imported "
                                 "externally as '{}' — pool state write-back will not run this frame",
                                 name, m_Graph.ResourceName(existing->Id));
#endif
        return RGBuffer{existing->Id};
    }
    RGResourceDesc rd;
    rd.Kind = RGResourceKind::Buffer;
    rd.SizeBytes = desc.size;
    rd.Name = name;
    const RGResourceId id = m_Graph.CreateResource(rd);
    m_Graph.MarkImported(id, RGImageLayout::Undefined); // buffers carry no layout
    SetPhysical(id, static_cast<uint64_t>(handle));
    m_Imports.push_back(ImportRec{id, RGResourceKind::Buffer, /*PoolBacked=*/true});
    return RGBuffer{id};
}

void RGFrame::AddBufferZeroInit(RGBuffer b, const char* passName)
{
    if (!b.IsValid())
        return;
    // vkCmdFillBuffer requires 4-byte offset/size granularity; sizes come from
    // user-authored blueprint JSON, so round DOWN rather than trust them. A
    // tail remainder < 4 bytes stays unfilled — declare 4-byte-multiple sizes.
    const uint64_t sizeBytes = m_Graph.ResourceDesc(b.Id).SizeBytes & ~uint64_t{3};
    if (sizeBytes == 0)
        return;
    m_ZeroInitBufferIds.push_back(b.Id);
    AddPass(
        passName ? passName : "BufferZeroInit", PassPhase::kEarlySetup,
        [&](RGPassBuilder& p) { p.Write(b, RGBufferWrite::CopyDst); },
        [b, sizeBytes](RGContext& ctx)
        {
            auto* cl = ctx.Cmd;
            const BufferHandle buf = ctx.GetBuffer(b);
            if (!cl || !buf.IsValid())
                return;
            cl->FillBuffer(buf, 0, sizeBytes, 0u);
        });
}

const RGFrame::ImportRec* RGFrame::FindImport(uint64_t physical, RGResourceKind kind) const
{
    for (const ImportRec& imp : m_Imports)
        if (imp.Kind == kind && m_Physical[imp.Id] == physical)
            return &imp;
    return nullptr;
}

bool RGPrepareContext::HasDeclaredTextureWrite(TextureHandle texture) const
{
    if (!m_Context.m_Frame || !texture.IsValid())
        return false;
    const auto& frame = *m_Context.m_Frame;
    const auto* import = frame.FindImport(static_cast<uint64_t>(texture), RGResourceKind::Texture);
    if (!import)
        return false;
    const auto& accesses = frame.Graph().Accesses();
    return std::any_of(accesses.begin(), accesses.end(), [resource = import->Id](const RGAccessRecord& access) {
        return access.Resource == resource && IsWrite(access.Access);
    });
}

RGTexture RGFrame::ImportExternalTexture(const char* name, TextureHandle handle,
                                         ResourceState currentState, TextureFormat format,
                                         uint32_t mips, uint32_t layers)
{
    // Dedup by physical handle: one physical = one resource = one hazard
    // state. First import's declaration wins.
    if (const ImportRec* existing = FindImport(static_cast<uint64_t>(handle), RGResourceKind::Texture))
    {
#ifndef NDEBUG
        const RGResourceDesc& rd = m_Graph.ResourceDesc(existing->Id);
        if (rd.Format != static_cast<uint32_t>(format) && format != TextureFormat{})
            Logger::Log::Warning("[RenderGraph] ImportExternalTexture('{}'): handle already imported as '{}' "
                                 "with a different declared format — first import wins",
                                 name, m_Graph.ResourceName(existing->Id));
#endif
        return RGTexture{existing->Id};
    }
#ifndef NDEBUG
    // A wrong declared format keys a pipeline variant that mismatches the
    // bound image (the sRGB-vs-UNORM alias class) — catch it at import time.
    if (format != TextureFormat{} && m_Device)
    {
        const TextureFormat actual = m_Device->GetTextureFormat(handle);
        if (actual != TextureFormat{} && actual != format)
            Logger::Log::Error("[RenderGraph] ImportExternalTexture('{}'): declared format {} != device format {}",
                               name, static_cast<uint32_t>(format), static_cast<uint32_t>(actual));
    }
#endif
    RGResourceDesc rd;
    rd.Kind = RGResourceKind::Texture;
    rd.MipLevels = mips;
    rd.ArrayLayers = layers;
    const TextureFormat resolvedFormat =
        (format == TextureFormat::Unknown && m_Device) ? m_Device->GetTextureFormat(handle) : format;
    rd.Format = static_cast<uint32_t>(resolvedFormat);
    rd.SampleCount = m_Device ? m_Device->GetTextureSampleCount(handle) : 1;
    // Record the physical extent: viewport/letterbox math reads the declared
    // desc at declaration time, before any command list exists.
    if (m_Device)
        m_Device->GetTextureSize(handle, rd.Width, rd.Height);
    // Mirror the physical's own claim, exactly as the desc-carrying import
    // paths do. An external import has no desc, so ask the device: a texture
    // whose sampled descriptors claim GENERAL must not have its sampled reads
    // transitioned to ShaderReadOnly (VUID-...-00344).
    rd.SampledInGeneralLayout = m_Device && m_Device->GetTextureSampledInGeneralLayout(handle);
    rd.UsageNotStated = true;
    rd.Name = name;
    const RGResourceId id = m_Graph.CreateResource(rd);
    m_Graph.MarkImported(id, ToImageLayout(currentState));
    SetPhysical(id, static_cast<uint64_t>(handle));
    m_Imports.push_back(ImportRec{id, RGResourceKind::Texture, /*PoolBacked=*/false});
    return RGTexture{id};
}

RGBuffer RGFrame::ImportExternalBuffer(const char* name, BufferHandle handle, uint64_t sizeBytes)
{
    if (const ImportRec* existing = FindImport(static_cast<uint64_t>(handle), RGResourceKind::Buffer))
        return RGBuffer{existing->Id};
    RGResourceDesc rd;
    rd.Kind = RGResourceKind::Buffer;
    rd.SizeBytes = sizeBytes;
    rd.Name = name;
    const RGResourceId id = m_Graph.CreateResource(rd);
    // Buffers carry no layout; MarkImported still arms the first-touch
    // cross-frame execution dependency (PendingImportSync).
    m_Graph.MarkImported(id, RGImageLayout::Undefined);
    SetPhysical(id, static_cast<uint64_t>(handle));
    m_Imports.push_back(ImportRec{id, RGResourceKind::Buffer, /*PoolBacked=*/false});
    return RGBuffer{id};
}

RGAccelerationStructure RGFrame::ImportAccelerationStructure(const char* name, TlasSlotHandle slot)
{
    if (!slot.IsValid())
        return {};
    if (const ImportRec* existing = FindImport(slot.id, RGResourceKind::AccelerationStructure))
        return RGAccelerationStructure{existing->Id};
    RGResourceDesc rd;
    rd.Kind = RGResourceKind::AccelerationStructure;
    rd.Name = name;
    const RGResourceId id = m_Graph.CreateResource(rd);
    m_Graph.MarkImported(id, RGImageLayout::Undefined);
    SetPhysical(id, slot.id);
    m_Imports.push_back(ImportRec{id, RGResourceKind::AccelerationStructure, /*PoolBacked=*/false});
    return RGAccelerationStructure{id};
}

RGTexture RGFrame::ImportBackbuffer(const char* name)
{
    if (!m_Device)
        return {};
    const TextureHandle img = m_Device->GetCurrentSwapchainImageHandle();
    if (!img.IsValid())
        return {};
    // Common → Undefined at barrier gen: a discarding first transition, which
    // is exactly right for an image whose prior contents are presentation
    // history. Format from the device so the pipeline format key is exact.
    const RGTexture t = ImportExternalTexture(name, img, ResourceState::Common,
                                              m_Device->GetSwapchainTextureFormat());
    MarkOutput(t);
    m_Backbuffer = t;
    return t;
}

RGPassId FindNonGraphicsBackbufferAccess(const RGGraph& graph, RGResourceId backbuffer)
{
    if (backbuffer == kInvalidId)
        return kInvalidId;
    for (const RGAccessRecord& a : graph.Accesses())
        if (a.Resource == backbuffer && graph.PassQueue(a.Pass) != RGQueue::Graphics)
            return a.Pass;
    return kInvalidId;
}

void RGFrame::WaitForPendingWork()
{
    // The old device already retired its work and destroyed these semaphores.
    if (!m_Device || m_DeviceRebuildGen != m_Device->GetDeviceRebuildGeneration())
        return;
    for (uint32_t q = 0; q < kQueueCount; ++q)
        if (m_TimelineCreated[q] && m_LastSignaled[q] > 0)
            m_Device->WaitTimelineSemaphoreValue(m_QueueTimelines[q], m_LastSignaled[q]);
}

void RGFrame::ReadCompletedTimelineValues(uint64_t (&outValues)[kQueueCount]) const
{
    for (uint32_t q = 0; q < kQueueCount; ++q)
    {
        outValues[q] = 0;
        // A failed query leaves 0, which keeps every wait on that queue.
        if (m_Device && m_TimelineCreated[q] && !m_Device->GetTimelineSemaphoreValue(m_QueueTimelines[q], outValues[q]))
            outValues[q] = 0;
    }
}

void RGFrame::Execute()
{
    // Each attempt has its own counters, including a replay or rejected owner.
    // Submission history and completion tokens remain monotonic/device-owned.
    m_Stats = FrameStats{};
    for (const auto& lifetime : m_ExecutionLifetimes)
        if (lifetime.expired())
        {
            m_Stats.ExecutionRejected = true;
            return;
        }
    if (m_TransientPool)
        m_TransientPool->ReclaimCompleted();
    const size_t passCount = m_Graph.PassCount();
    if (passCount == 0)
        return;

    // Structural guard for the backbuffer's queue contract (the rule is stated
    // on FindNonGraphicsBackbufferAccess). Declaration is where a compute final
    // blit would be introduced and nothing downstream would report it; one
    // linear scan over declared accesses, compiled out of release.
    assert(FindNonGraphicsBackbufferAccess(m_Graph, m_Backbuffer.Id) == kInvalidId &&
           "RenderGraph: the backbuffer may only be accessed by graphics-queue passes");

    // A2 STEP-0: pre-record serial-floor brackets. Always-on, a handful of
    // steady_clock pairs per frame, zero allocations. m_Stats was reset in
    // Execute, so all brackets describe this attempt, including replays.
    using RGClock = std::chrono::steady_clock;
    auto elapsedMs = [](RGClock::time_point begin) {
        return std::chrono::duration<double, std::milli>(RGClock::now() - begin).count();
    };

    const auto compileBegin = RGClock::now();
    m_Graph.Compile();
    GetGlobalFrameRebuildMeter().NoteRebuild(RendererTableKind::RenderGraphCompile);
    m_Stats.CompileMs = elapsedMs(compileBegin);

    std::array<IDevice::GpuSyncToken, kQueueCount> submissions{};
    size_t submittedQueueCount = 0;
    if (m_Graph.LivePassCount() == 0)
    {
        // The classic immediate-mode trap: everything declared, nothing anchored.
        Logger::Log::Warning(
            "[RenderGraph] all {} declared passes were culled — no external sink declared this frame "
            "(missing MarkOutput / import?)",
            passCount);
    }
    else
    {
        const auto scheduleBegin = RGClock::now();
        m_Graph.Schedule();
        m_Graph.PlaceQueues(m_PhysicalQueueOf);
        m_Stats.ScheduleMs = elapsedMs(scheduleBegin);

        m_Graph.ResetResourceAliases();

        // Realize transients AFTER Schedule + PlaceQueues so disjoint single-queue
        // transients can share one physical resource and one barrier-cell timeline.
        CollectTransferUsage(m_Graph, m_ScratchTransferUsage);
        for (const RequiredTransferUsage& r : m_RequiredTransferUsage)
        {
            assert(r.Id < m_ScratchTransferUsage.size() && "RequireTransferUsage with a stale resource id");
            m_ScratchTransferUsage[r.Id] |= r.Usage;
        }

        const size_t resCount = m_Graph.ResourceCount();
        constexpr uint32_t kUnscheduledSlot = std::numeric_limits<uint32_t>::max();
        m_ScratchAliasFirstSlot.assign(resCount, kUnscheduledSlot);
        m_ScratchAliasLastSlot.assign(resCount, 0u);
        m_ScratchAliasQueueMask.assign(resCount, 0u);
        const auto& scheduled = m_Graph.ScheduledOrder();
        const auto& allAccesses = m_Graph.Accesses();
        m_ScratchAliasPassUsed.assign(m_Graph.PassCount(), 0u);
        m_ScratchAliasPassSlot.assign(m_Graph.PassCount(), 0u);
        for (uint32_t si = 0; si < static_cast<uint32_t>(scheduled.size()); ++si)
        {
            const RGPassId p = scheduled[si];
            m_ScratchAliasPassUsed[p] = 1u;
            m_ScratchAliasPassSlot[p] = si;
        }
        for (const RGAccessRecord& a : allAccesses)
        {
            if (a.Pass >= m_ScratchAliasPassUsed.size() || !m_ScratchAliasPassUsed[a.Pass])
                continue;
            const uint32_t si = m_ScratchAliasPassSlot[a.Pass];
            const uint8_t execQ = static_cast<uint8_t>(m_Graph.PassExecutionQueue(a.Pass));
            const uint8_t physQ = m_PhysicalQueueOf[execQ];
            if (m_ScratchAliasFirstSlot[a.Resource] == kUnscheduledSlot)
            {
                m_ScratchAliasFirstSlot[a.Resource] = si;
                m_ScratchAliasLastSlot[a.Resource] = si;
            }
            else
            {
                m_ScratchAliasFirstSlot[a.Resource] = std::min(m_ScratchAliasFirstSlot[a.Resource], si);
                m_ScratchAliasLastSlot[a.Resource] = std::max(m_ScratchAliasLastSlot[a.Resource], si);
            }
            m_ScratchAliasQueueMask[a.Resource] |= static_cast<uint8_t>(1u << physQ);
        }
        for (RGResourceId r = 0; r < resCount; ++r)
        {
            if (m_Graph.IsExternal(r) || m_Graph.ExportLayout(r) != RGImageLayout::Undefined)
                m_ScratchAliasLastSlot[r] = kUnscheduledSlot;
        }

        const char* aliasEnv = std::getenv("GE_RG_TRANSIENT_ALIASING");
        const bool envAliasEnabled =
            aliasEnv == nullptr || aliasEnv[0] == '\0' ||
            (std::strcmp(aliasEnv, "0") != 0 && std::strcmp(aliasEnv, "false") != 0 &&
             std::strcmp(aliasEnv, "FALSE") != 0 && std::strcmp(aliasEnv, "off") != 0 &&
             std::strcmp(aliasEnv, "OFF") != 0 && std::strcmp(aliasEnv, "no") != 0 &&
             std::strcmp(aliasEnv, "NO") != 0);
        const bool allowAliasing = !m_Device->DebugFillsNewResourcesWithNaN() && envAliasEnabled;

        auto realizeAliased = [&](auto& pending, auto& indices, auto& slots, bool isTexture,
                                  uint32_t& aliasedCount, auto&& acquireFn)
        {
            indices.clear();
            for (size_t i = 0; i < pending.size(); ++i)
            {
                if (m_Graph.IsResourceUsed(pending[i].Id))
                {
                    if constexpr (requires { pending[i].Desc.usage; })
                    {
                        if (isTexture)
                            pending[i].Desc.usage |= m_ScratchTransferUsage[pending[i].Id];
                    }
                    indices.push_back(i);
                }
            }
            std::sort(indices.begin(), indices.end(), [&](size_t lhs, size_t rhs) {
                const RGResourceId idL = pending[lhs].Id;
                const RGResourceId idR = pending[rhs].Id;
                if (m_ScratchAliasFirstSlot[idL] != m_ScratchAliasFirstSlot[idR])
                    return m_ScratchAliasFirstSlot[idL] < m_ScratchAliasFirstSlot[idR];
                return idL < idR;
            });

            slots.clear();
            using SlotT = typename std::decay_t<decltype(slots)>::value_type;
            for (size_t idx : indices)
            {
                const auto& item = pending[idx];
                const uint8_t qMask = m_ScratchAliasQueueMask[item.Id];
                const uint32_t fSlot = m_ScratchAliasFirstSlot[item.Id];
                const uint32_t lSlot = m_ScratchAliasLastSlot[item.Id];
                const bool aliasEligible =
                    allowAliasing && fSlot != kUnscheduledSlot && std::has_single_bit(qMask) &&
                    (!isTexture || m_Graph.ExportLayout(item.Id) == RGImageLayout::Undefined);
                bool aliased = false;
                if (aliasEligible)
                {
                    for (SlotT& slot : slots)
                    {
                        if (slot.PhysQueueMask == qMask && slot.LastSlot < fSlot && DescEqual(slot.Desc, item.Desc))
                        {
                            SetPhysical(item.Id, static_cast<uint64_t>(slot.Handle));
                            m_Graph.SetResourceAlias(item.Id, slot.CanonicalId);
                            slot.LastSlot = lSlot;
                            ++aliasedCount;
                            m_Stats.AliasedTransientBytes += EstimateBytes(item.Desc);
                            aliased = true;
                            break;
                        }
                    }
                }
                if (!aliased)
                {
                    const auto handle = acquireFn(item.Desc);
                    SetPhysical(item.Id, static_cast<uint64_t>(handle));
                    if (handle.IsValid() && aliasEligible && !m_Graph.IsExternal(item.Id))
                        slots.push_back(SlotT{item.Desc, handle, item.Id, lSlot, qMask});
                }
            }
        };

        realizeAliased(m_PendingTex, m_ScratchAliasTexIndices, m_ScratchAliasTexSlots, /*isTexture=*/true,
                       m_Stats.AliasedTransientTextures,
                       [this](const TextureDesc& desc) { return m_TransientPool->AcquireTexture(desc, m_FrameIndex); });
        realizeAliased(m_PendingBuf, m_ScratchAliasBufIndices, m_ScratchAliasBufSlots, /*isTexture=*/false,
                       m_Stats.AliasedTransientBuffers,
                       [this](const BufferDesc& desc) { return m_TransientPool->AcquireBuffer(desc, m_FrameIndex); });

        const auto barriersBegin = RGClock::now();
        m_Graph.GenerateBarriers(m_PhysicalQueueOf);
        m_Stats.GenerateBarriersMs = elapsedMs(barriersBegin);

        const auto planBegin = RGClock::now();
        // An imported physical is the same resource from frame to frame: the plan orders this
        // frame's accesses to it after earlier frames' accesses on other queues.
        for (const ImportRec& imp : m_Imports)
            m_Graph.SetCrossFramePhysical(imp.Id, m_Physical[imp.Id]);
        uint64_t completedValues[kQueueCount];
        ReadCompletedTimelineValues(completedValues);
        m_Graph.SetCompletedTimelineValues(completedValues);
        m_Graph.BuildSubmissionPlan(m_PhysicalQueueOf,
                                    m_Device->GetCapabilities().prefersPassScopedSubmissions);
        m_Stats.BuildSubmissionPlanMs = elapsedMs(planBegin);

        // Record real command buffers per submission (barriers → render passes →
        // pass lambdas with ctx.Cmd) and submit with timeline-semaphore sync.
        if (!PreparePasses())
        {
            MaintainPools();
            return;
        }
        const auto recordBegin = RGClock::now();
        std::array<uint64_t, kQueueCount> previousSignals{};
        std::ranges::copy(m_LastSignaled, previousSignals.begin());
        RecordAndSubmit();
        for (size_t queue = 0; queue < kQueueCount; ++queue)
        {
            if (m_LastSignaled[queue] != previousSignals[queue])
                submissions[submittedQueueCount++] = {m_QueueTimelines[queue], m_LastSignaled[queue]};
        }
        m_Stats.RecordAndSubmitMs = elapsedMs(recordBegin);
        // Only a frame that reached submission counts: an abandoned or
        // all-culled frame leaves the count where it was, which is what the
        // declare-side histories compare against.
        ++m_SubmittedFrameCount;

        // C3 write-back: the pool must carry each imported texture's end-of-frame
        // layout into the next frame (no execute-time staleness). Gate on
        // USED-by-a-live-pass, matching barrier generation: a live-but-not-
        // needed access (a depth attachment nobody samples) still transitions
        // the physical, and skipping its write-back would seed the next
        // frame's authoritative oldLayout from a stale pool state.
        //
        // The transfer usage derived from this frame's declared copies rides
        // the same write-back: an import's physical predates the declaration,
        // so the pool widens it on its next materialization — the transient
        // rule (usage follows the declared copy, never the desc) applied one
        // frame late, which is the earliest the physical can change hands.
        for (const ImportRec& imp : m_Imports)
        {
            if (!imp.PoolBacked || imp.Kind != RGResourceKind::Texture || !m_Graph.IsResourceUsed(imp.Id))
                continue;
            const char* name = m_Graph.ResourceName(imp.Id);
            m_PersistentPool->SetState(name, ToResourceState(m_Graph.FinalLayout(imp.Id)));
            if (m_ScratchTransferUsage[imp.Id] != 0)
                m_PersistentPool->RequireTextureUsage(name,
                                                      static_cast<TextureUsage>(m_ScratchTransferUsage[imp.Id]));
        }
        // Zero-init discharge: only an EXECUTED frame's fill counts. A frame
        // that declared the fill but was abandoned before Execute (swapchain
        // acquire failure, HDR recheck) never reaches here, so the pool arm
        // survives and the next importer re-schedules the fill.
        for (const RGResourceId id : m_ZeroInitBufferIds)
            m_PersistentPool->MarkBufferZeroFilled(m_Graph.ResourceName(id));
        for (const ContentKeySlot& slot : m_ContentKeySlots)
            if (slot.Committed)
                m_PersistentPool->SetBufferContentKey(m_Graph.ResourceName(slot.Buffer), slot.Key);
        // Same discharge rule for imported history textures: the arm clears only
        // when the frame that declared the rewrite actually executed.
        for (const RGResourceId id : m_InitializedTextureIds)
            m_PersistentPool->MarkTextureInitialized(m_Graph.ResourceName(id));
    }

    // Pool maintenance every frame (also when everything culled): transients
    // free, idle entries — incl. a hidden view's persistents — age out.
    MaintainPools(std::span(submissions).first(submittedQueueCount));
}

void RGFrame::MaintainPools(std::span<const IDevice::GpuSyncToken> submissions)
{
    // A legacy Vulkan graph has no timeline proof that its frame resources can be reused.
    // On the single-queue path one graphics fence covers the recorded work, including
    // earlier uploads and other accesses to resources carried between frames.
    if (m_Device->GetAPI() == GraphicsAPI::Vulkan &&
        std::ranges::any_of(submissions, [](const auto& token) { return !token.IsValid(); }) &&
        std::ranges::equal(m_PhysicalQueueOf, kSingleQueueMap) &&
        m_Device->WaitForSubmittedQueueWork(IDevice::QueueType::Graphics))
    {
        submissions = {};
    }
    m_TransientPool->ReleaseFrame(m_FrameIndex, submissions);
    m_TransientPool->EvictIdle(m_FrameIndex, kTransientMaxIdleFrames);
    // The frame that retires a physical can still read it, and that frame is complete only after the
    // device's BeginFrame GetFramesInFlight() frames later. So the retire window is the device's pacing.
    m_PersistentPool->TickPoolElements(m_FrameIndex, kPersistentMaxIdleFrames,
                                       m_Device->GetFramesInFlight());
}

} // namespace GameEngine::Rendering::RenderGraph
