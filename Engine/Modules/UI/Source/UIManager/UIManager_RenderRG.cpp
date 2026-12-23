#include "Mathematics/Interpolation.h"
#include "Mathematics/Vector2.h"
#include "UI/UIManager.h"

#include "Logger/Logger.h"
#include "Platform/SystemMetrics.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/ReverseZ.h"
#include "../HudRaster/HudRasterCache.h"
#include "../UIOpaqueInteriors.h"
#include "UI/CaretBlink.h"
#include "UI/UIFrameBufferRing.h"
#include "UI/UIPrimitive.h"
#include "UI/UITextureRegistry.h"

#include <algorithm>
#include <cassert>
#include <span>

using namespace GameEngine;
using namespace GameEngine::Rendering;

#if defined(GE_HAVE_YOGA) && GE_HAVE_YOGA
namespace
{

// The opaque pre-pass's D16 depth target, at the UI target's size. Invalid
// when that size is not known at declaration or the target is multisampled.
RenderGraph::RGTexture CreateOverlayDepth(RenderGraph::RGFrame& frame, RenderGraph::RGTexture target,
                                          IDevice& device)
{
    const RenderGraph::RGResourceDesc& targetDesc = frame.Graph().ResourceDesc(target.Id);
    uint32_t width = targetDesc.Width;
    uint32_t height = targetDesc.Height;
    if ((width == 0 || height == 0) && frame.IsBackbuffer(target))
        device.GetSwapchainSize(width, height);
    if (width == 0 || height == 0 || targetDesc.SampleCount != 1)
        return {};

    TextureDesc desc{};
    desc.width = width;
    desc.height = height;
    desc.depth = 1;
    desc.mipLevels = 1;
    desc.arrayLayers = 1;
    desc.sampleCount = 1;
    desc.format = static_cast<uint32_t>(TextureFormat::D16_UNORM);
    desc.usage = static_cast<uint32_t>(TextureUsage::DepthStencil);
    desc.debugName = "UI Overlay Depth";
    return frame.CreateTexture("UI Overlay Depth", desc);
}

void SetScissorRect(CommandList& cmd, const Mathematics::RectInt& rect)
{
    cmd.SetScissor(static_cast<uint32_t>(rect.X), static_cast<uint32_t>(rect.Y),
                   static_cast<uint32_t>(rect.Width), static_cast<uint32_t>(rect.Height));
}

// The main draw over the pre-pass depth: it writes no depth, and Greater is strict, so a
// primitive's own interior, which the pre-pass painted at the equal depth, fails.
Rendering::PipelineDesc OverPrePassDepth(Rendering::PipelineDesc desc)
{
    desc.depthStencilState.depthTestEnable = true;
    desc.depthStencilState.depthWriteEnable = false;
    desc.depthStencilState.depthCompareOp = CompareOp::Greater;
    return desc;
}

} // namespace
#endif

void UIManager::SetHudRasterCacheEnabled(bool enabled)
{
    if (!enabled)
        m_HudRasterCache.reset();
    else if (!m_HudRasterCache && m_Device)
        m_HudRasterCache = std::make_unique<UI::HudRasterCache>(*m_Device);
}

// RenderGraph pass of the SDF UI renderer — the only render path since the
// retained twin was deleted. Declared fresh every frame: no retained pass
// state, no bindingsHash/targetHash recreate machinery. The viewport is the
// engine's one orientation — a positive-height rect, clip +Y on its top row —
// and ui_sdf.vert maps its top-left-origin pixels into that. SdfPushConstants
// block: the UI shader outputs LINEAR, the terminal encode owns the only OETF.
int UIManager::ResolveOutputEncoding(UI::UITargetSpace targetSpace)
{
    static_assert(UI::UITargetSpace::kKindCount == 5,
                  "A new UITargetSpace needs an outputEncoding arm here.");
    switch (targetSpace.GetKind())
    {
    case UI::UITargetSpace::Kind::EncodedSrgb:
        return 1;
    case UI::UITargetSpace::Kind::HdrPq:
        return 2;
    case UI::UITargetSpace::Kind::Hlg:
        return 3;
    case UI::UITargetSpace::Kind::ScRgb:
        return 4;
    case UI::UITargetSpace::Kind::LinearSdr:
    case UI::UITargetSpace::Kind::Count: // size sentinel; no factory produces it
        break;
    }
    return 0;
}

UIManager::TextCoverageConstants UIManager::ResolveTextCoverageConstants(
    float contrast, float blendGamma, UI::UITargetSpace targetSpace)
{
    static_assert(UI::UITargetSpace::kKindCount == 5,
                  "A new UITargetSpace needs a blend-space arm here: a target that "
                  "interpolates raw sRGB-encoded bytes must resolve BlendSpaceEncoded = 1 "
                  "(the shader's Skia-direction retarget) — and its pins in "
                  "TextCoverageCorrectionTests must be updated with it.");
    // EncodedSrgb is the one attachment that interpolates raw sRGB-encoded
    // bytes; it selects the shader's Skia-direction retarget arm. Every other
    // space — LinearSdr and the three HDR flavours — is a linear-light
    // attachment: the ROP interpolates linear values and the terminal encode
    // owns the OETF. blendGamma names the TARGET space in both arms, so it
    // passes through un-gated: at its 0 default the linear arm is the
    // identity retarget by mathematics, while the encoded arm selects the
    // full Skia-direction correction (area-exact ink out of an encoded
    // source-over — Chrome's SK_GAMMA_SRGB configuration).
    const int blendSpaceEncoded =
        targetSpace.GetKind() == UI::UITargetSpace::Kind::EncodedSrgb ? 1 : 0;
    return TextCoverageConstants{Math::Clamp01(contrast),
                                 std::clamp(blendGamma, 0.0f, 4.0f), blendSpaceEncoded};
}

bool UIManager::RenderRG(RenderGraph::RGFrame& frame, RenderGraph::RGTexture target,
                         UI::UITargetSpace targetSpace)
{
    // Default arm: the UI owns the target and clears it (editor chrome path).
    return RenderRG(frame, target, targetSpace, RenderGraph::RGLoadOp::Clear);
}

bool UIManager::RenderRG(RenderGraph::RGFrame& frame, RenderGraph::RGTexture target,
                         UI::UITargetSpace targetSpace, RenderGraph::RGLoadOp loadOp)
{
#if defined(GE_HAVE_YOGA) && GE_HAVE_YOGA
    if (!target.IsValid() || !m_Device)
        return false;

    // Per-frame prep (init, styles, primitives, ring uploads). The pass is
    // declared even on zero-draw or
    // unready (!fd.ready: no root / shaders missing) frames — the UI pass is
    // the target's CLEARER (it absorbed the old Editor.ClearPresentationTarget),
    // and a presented target must never hold unwritten memory. The exec body
    // keeps every draw early-out; the attachment ClearOps run regardless.
    const SdfFrameData fd = PrepareSdfFrameData();

    // Resolve each deferred binding into the retained buffer; skip a stale publish,
    // so its slot keeps its last texture. Execute writes through the reservation,
    // so a slot released before it runs stays as is.
    if (!m_SdfResolvedRGBindingsFrame.IsFor(frame))
    {
        m_SdfResolvedRGBindings.clear();
        m_SdfResolvedRGBindingsFrame.Stamp(frame);
    }
    const RenderGraph::RGFrameStamp resolvedFrame = m_SdfResolvedRGBindingsFrame;
    const size_t resolvedStart = m_SdfResolvedRGBindings.size();
    for (const auto& binding : m_SdfDeferredRGBindings)
    {
        if (binding.ExternalName.empty())
            continue; // old-arm-only binding (rgRef) — not consumable here
        const auto itPub = m_ExternalRGPublished.find(binding.ExternalName);
        if (itPub == m_ExternalRGPublished.end())
            continue;
        const PublishedRGTexture& pub = itPub->second;
        if (!pub.For.IsFor(frame) || pub.TexId == RenderGraph::kInvalidId)
            continue; // stale publish — never consume a foreign frame's id
        m_SdfResolvedRGBindings.push_back({binding.Reservation, pub.TexId});
    }
    const size_t resolvedCount = m_SdfResolvedRGBindings.size() - resolvedStart;

    // Collect any active CSS backdrop-filter blur reservations (zero work when none).
    std::vector<::GenerationalVector::Handle> backdropReservations;
    float maxBackdropBlurRadius = 0.0f;
    float backdropSaturate = 1.0f;
    for (const auto& binding : m_SdfDeferredRGBindings)
    {
        if (binding.ExternalName == "__ui_backdrop_blur" && binding.Reservation.IsValid())
        {
            backdropReservations.push_back(binding.Reservation);
            if (binding.BlurRadiusPx >= maxBackdropBlurRadius)
            {
                maxBackdropBlurRadius = binding.BlurRadiusPx;
                backdropSaturate = binding.BackdropSaturate;
            }
        }
    }

    const BufferHandle primBuf      = m_SdfPrimRing ? m_SdfPrimRing->GetBuffer() : BufferHandle{};
    const BufferHandle clipBuf      = m_SdfClipRing ? m_SdfClipRing->GetBuffer() : BufferHandle{};
    const BufferHandle drawOrderBuf = m_SdfDrawOrderRing ? m_SdfDrawOrderRing->GetBuffer() : BufferHandle{};
    const BufferHandle transformBuf = m_SdfTransformRing ? m_SdfTransformRing->GetBuffer() : BufferHandle{};

    const bool uploadsOk = fd.UploadsOk;

    // Output encoding resolves before pipeline selection: it feeds both the
    // push constants and the subpixel activation gate. Both derive from the
    // HOST-declared target space — never from the display (#784): an SDR
    // offscreen attachment stays unlifted (and subpixel-eligible) under an
    // HDR display, and an HDR-bound attachment takes its lift under an SDR
    // display.
    const int outputEncoding = ResolveOutputEncoding(targetSpace);

    // The encoded-blend target selects the UI_BLEND_SPACE_ENCODED shader
    // variants: paint adapters pass CSS bytes raw and encode sampled linear
    // sources, so the ROP interpolates encoded values (#767). A build staged
    // without the variant renders NOTHING into an encoded declaration (the
    // clear still runs — the pass owns the target) rather than silently
    // blending in the wrong space.
    const bool blendEncoded =
        targetSpace.GetKind() == UI::UITargetSpace::Kind::EncodedSrgb;
#if defined(GE_DEV_DIAG)
    if (blendEncoded && !m_SdfEncodedVariantAvailable)
    {
        static bool s_WarnedEncodedVariantMissing = false;
        if (!s_WarnedEncodedVariantMissing)
        {
            s_WarnedEncodedVariantMissing = true;
            Logger::Log::Warning(
                "[UI] target declared EncodedSrgb but the encoded shader variant is not "
                "staged — UI draws are skipped (clear-only frames)");
        }
    }
#endif

    // Subpixel RGB text AA swaps in the dual-source pipeline twin — the twin
    // of whichever blend-space variant the target selected. Every gate miss
    // (setting off, HDR-space target, no dualSrcBlend, no staged variant)
    // lands on the matching grayscale pipeline — same draws, never dropped
    // content and never a wrong-space pipeline.
    const bool subpixelActive = ResolveTextSubpixelActive(
        m_TextSubpixelAA, outputEncoding,
        m_Device->GetCapabilities().supportsDualSourceBlending,
        blendEncoded ? m_SdfSubpixelEncodedVariantAvailable : m_SdfSubpixelVariantAvailable);
    m_LastResolvedOutputEncoding = outputEncoding;
    m_LastTextSubpixelActive = subpixelActive;

    // Text-correction constants resolve at declare time with the rest of the
    // target-space translation: the attachment's blend space selects the
    // retarget arm, in this one place.
    const TextCoverageConstants textCoverage =
        ResolveTextCoverageConstants(m_TextContrast, m_TextBlendGamma, targetSpace);

    // Determine whether CSS backdrop-filter requires splitting the draw around a 2-pass blur.
    size_t firstBackdropDrawIdx = fd.DrawCount;
    bool useBackdropBlur = false;
    if (!backdropReservations.empty() && fd.Ready && uploadsOk &&
        m_BackdropBlurAvailable && m_SamplerClamp.IsValid() && m_SdfTextureRegistry &&
        fd.TargetW >= 2 && fd.TargetH >= 2)
    {
        const RenderGraph::RGResourceDesc& targetDesc = frame.Graph().ResourceDesc(target.Id);
        const bool sampleableSingleSample =
            (targetDesc.Usage & static_cast<uint32_t>(TextureUsage::ShaderResource)) != 0 &&
            targetDesc.SampleCount == 1;
        if (sampleableSingleSample)
        {
            const size_t primCount = m_PersistentPrimitives.size();
            for (size_t i = 0; i < m_DrawOrder.size(); ++i)
            {
                const uint32_t slot = m_DrawOrder[i];
                if (slot >= primCount)
                    continue;
                const UI::UIPrimitive& p = m_PersistentPrimitives[slot];
                if ((p.ModeAndFlags & 0x7u) != static_cast<uint32_t>(UI::PrimitiveMode::Textured))
                    continue;
                for (const auto& res : backdropReservations)
                {
                    if (p.TextureIndex == res.Index())
                    {
                        firstBackdropDrawIdx = i;
                        useBackdropBlur = true;
                        break;
                    }
                }
                if (useBackdropBlur)
                    break;
            }
        }
    }

    // The opaque pre-pass runs when any interior is listed and its pipeline
    // for this target space is staged; its depth target lives this frame only.
    const BufferHandle opaqueBuf = m_SdfOpaqueRing ? m_SdfOpaqueRing->GetBuffer() : BufferHandle{};
    const uint32_t opaqueCount = static_cast<uint32_t>(m_SdfOpaqueInteriors->Interiors().size());
    const bool opaqueStaged =
        m_OpaquePrePassEnabled && (blendEncoded ? m_SdfOpaqueEncodedAvailable : m_SdfOpaqueAvailable);
    const RenderGraph::RGTexture opaqueDepth =
        !useBackdropBlur && uploadsOk && opaqueStaged && opaqueCount > 0 && opaqueBuf.IsValid()
            ? CreateOverlayDepth(frame, target, *m_Device)
            : RenderGraph::RGTexture{};

    // The HUD raster cache takes an overlay that loads the target when it can
    // reproduce the raster: the SDR pipelines without the subpixel twin or the
    // pre-pass depth, and only textures whose changes the registry counts.
    const bool hudRasterApplies =
        !useBackdropBlur &&
        m_HudRasterCache && loadOp == RenderGraph::RGLoadOp::Load && fd.Ready && uploadsOk &&
        outputEncoding <= 1 && !subpixelActive && !opaqueDepth.IsValid() &&
        (!blendEncoded || m_SdfEncodedVariantAvailable) && m_SdfTextureRegistry && m_SamplerNearestClamp.IsValid() &&
        m_SdfDeferredRGBindings.empty() && m_ExternalDeviceTextures.empty() &&
        m_ExternalRGRegistrations.empty() && m_BackgroundImages.PendingCount() == 0;
    UI::HudRasterCache::FramePlan hudRaster;
    if (hudRasterApplies)
    {
        UI::HudRasterCache::Inputs inputs;
        inputs.Content.Primitives = m_PersistentPrimitives;
        inputs.Content.DrawOrder = m_DrawOrder;
        inputs.Content.Clips = std::span(m_PersistentClipRects)
                                   .first(std::min<size_t>(m_ClipAllocator.GetTotalSlots(),
                                                           m_PersistentClipRects.size()));
        inputs.Content.Transforms =
            std::span(m_PersistentTransforms)
                .first(std::min<size_t>(std::max<size_t>(1, m_TransformAllocator.GetTotalSlots()),
                                        m_PersistentTransforms.size()));
        inputs.Content.Parameters = {
            .SampledTextureRevision = m_SdfTextureRegistry->GetSampledContentRevision(),
            .DeviceGeneration = m_DeviceRebuildGeneration,
            .TargetWidth = fd.TargetW,
            .TargetHeight = fd.TargetH,
            .TargetFormat = frame.Graph().ResourceDesc(target.Id).Format,
            .OutputEncoding = outputEncoding,
            .TextContrast = textCoverage.Contrast,
            .TextBlendGamma = textCoverage.BlendGamma,
            .EdgeSoftness = std::max(0.01f, m_TextSmoothingGamma),
            .LayoutWidth = m_LastLayoutWidth,
            .LayoutHeight = m_LastLayoutHeight};
        inputs.PrimitiveVersion = m_PrimitiveStoreVersion;
        inputs.ClipVersion = m_ClipStoreVersion;
        inputs.TransformVersion = m_TransformStoreVersion;
        inputs.DrawOrderVersion = m_DrawOrderStoreVersion;
        hudRaster = m_HudRasterCache->Plan(frame, target, inputs);
    }
    // The cache already holds this frame's raster: only the composite runs.
    if (hudRaster.Cache.IsValid() && !hudRaster.Fill)
    {
        m_HudRasterCache->DeclareComposite(frame, target, hudRaster, m_SamplerNearestClamp);
        return true;
    }

    if (useBackdropBlur)
    {
        // Shared helper that executes a draw-order slice [rangeStart, rangeEnd) using the
        // SDF pipeline and ring buffers. Keeping this local avoids duplicating setup across
        // PreBackdrop and PostBackdrop while keeping the non-backdrop fast path untouched.
        auto executeSlice = [this, resolvedStart, resolvedCount, resolvedFrame, primBuf, clipBuf,
                             drawOrderBuf, transformBuf, uploadsOk, outputEncoding, subpixelActive,
                             blendEncoded, textCoverage, backdropReservations](
                                RenderGraph::RGContext& ctx, size_t rangeStart, size_t rangeEnd,
                                RenderGraph::RGTexture blurFinalTex, bool updateResolvedBindings)
        {
            if (updateResolvedBindings && m_SdfTextureRegistry)
            {
                assert(m_SdfResolvedRGBindingsFrame.Frame == resolvedFrame.Frame &&
                       m_SdfResolvedRGBindingsFrame.FrameIndex == resolvedFrame.FrameIndex &&
                       "RenderRG execute ran after another frame cleared resolved bindings");
                assert(resolvedStart + resolvedCount <= m_SdfResolvedRGBindings.size() &&
                       "RenderRG resolved binding range exceeds retained buffer");
                (void)resolvedFrame;
                const size_t resolvedEnd = resolvedStart + resolvedCount;
                for (size_t index = resolvedStart; index < resolvedEnd; ++index)
                {
                    const ResolvedRGTextureBinding& binding = m_SdfResolvedRGBindings[index];
                    const TextureHandle physical = ctx.GetTexture(RenderGraph::RGTexture{binding.TexId});
                    if (physical.IsValid())
                        m_SdfTextureRegistry->UpdateSlot(binding.Reservation, physical);
                }
            }
            if (blurFinalTex.IsValid() && m_SdfTextureRegistry)
            {
                const TextureHandle blurPhysical = ctx.GetTexture(blurFinalTex);
                if (blurPhysical.IsValid())
                {
                    for (const auto& res : backdropReservations)
                        m_SdfTextureRegistry->UpdateSlot(res, blurPhysical);
                }
            }

            const size_t drawCount = m_DrawOrder.size();
            if (!uploadsOk || drawCount == 0 || rangeStart >= rangeEnd || rangeStart >= drawCount)
                return;
            rangeEnd = std::min(rangeEnd, drawCount);
            const size_t totalSlots = m_PrimitiveAllocator.GetTotalSlots();
            if (totalSlots == 0)
                return;
            if (blendEncoded && !m_SdfEncodedVariantAvailable)
                return;

            const uint32_t frameIdx = m_Device->GetFrameIndex();
            const auto hdrState = m_Device->GetHdrOutputState();

            Rendering::GraphicsPipelineId& pipelineId =
                blendEncoded
                    ? (subpixelActive ? m_SdfPipelineIdSubpixelEncoded : m_SdfPipelineIdEncoded)
                    : (subpixelActive ? m_SdfPipelineIdSubpixel : m_SdfPipelineId);
            if (!pipelineId.IsValid())
            {
                Rendering::PipelineDesc& pipelineDesc =
                    blendEncoded ? (subpixelActive ? m_SdfPipelineDescSubpixelEncoded
                                                   : m_SdfPipelineDescEncoded)
                                 : (subpixelActive ? m_SdfPipelineDescSubpixel : m_SdfPipelineDesc);
                pipelineDesc.debugName =
                    blendEncoded ? (subpixelActive ? "UI_SDF_Subpixel_Encoded" : "UI_SDF_Encoded")
                                 : (subpixelActive ? "UI_SDF_Subpixel" : "UI_SDF");
                pipelineId = Rendering::PipelineDescTranslator::InternGraphics(*m_Device, pipelineDesc);
            }
            const PipelineHandle pipeline = ctx.GetOrCreatePipelineVariant(pipelineId);
            if (!pipeline.IsValid())
                return;
            ctx.Cmd->SetPipeline(pipeline);

            uint32_t w = m_LastLayoutWidth;
            uint32_t h = m_LastLayoutHeight;
            if (w == 0 || h == 0)
                m_Device->GetSwapchainSize(w, h);

            ctx.Cmd->SetViewport(0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h));
            ctx.Cmd->SetScissor(0, 0, w, h);

            SdfPushConstants pc{};
            pc.TargetSize[0] = static_cast<float>(w);
            pc.TargetSize[1] = static_cast<float>(h);
            pc.TimeSeconds = m_Time;
            pc.CaretPhaseTogglesPerSecond =
                UI::CaretPhaseTogglesPerSecond(Platform::GetCaretBlinkHalfPeriod());
            pc.TextContrast = textCoverage.Contrast;
            pc.TextBlendGamma = textCoverage.BlendGamma;
            pc.TextBlendSpaceEncoded = textCoverage.BlendSpaceEncoded;
            pc.EdgeSoftness = std::max(0.01f, m_TextSmoothingGamma);
            pc.OutputEncoding = outputEncoding;
            const float deviceWhite =
                std::clamp(hdrState.staticMetadata.paperWhiteNits, kHdrPaperWhiteFloorNits, 1000.0f);
            pc.PaperWhiteNits = m_HdrUiPaperWhiteNits > 0.0f
                ? std::clamp(m_HdrUiPaperWhiteNits, 40.0f, 350.0f)
                : deviceWhite;
            pc.DeviceWhiteNits = deviceWhite;
            pc.BlackLiftNits = m_HdrUiBlackLiftNits >= 0.0f
                ? m_HdrUiBlackLiftNits
                : (pc.OutputEncoding >= 2
                       ? std::clamp(hdrState.staticMetadata.minMasteringLuminance,
                                    kHdrUiBlackLiftMinNits, kHdrUiBlackLiftMaxNits)
                       : 0.0f);
            if (!primBuf.IsValid() || !drawOrderBuf.IsValid() || !transformBuf.IsValid())
                return;

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_SdfSsboSetLayout;
            dsDesc.debugName = "UISdf_SSBO_Set";
            dsDesc.transient = true;
            DescriptorSetHandle ssboSet = m_Device->CreateDescriptorSet(dsDesc);
            if (!ssboSet.IsValid())
                return;

            const size_t primBytes = totalSlots * sizeof(UI::UIPrimitive);
            m_Device->UpdateStorageBufferBinding(ssboSet, 0, primBuf, m_SdfPrimRing->GetFrameOffset(frameIdx), primBytes);
            if (clipBuf.IsValid())
            {
                const size_t clipSlots = m_ClipAllocator.GetTotalSlots();
                const size_t clipBytes = std::max(clipSlots, size_t(1)) * sizeof(UI::UIClipRect);
                m_Device->UpdateStorageBufferBinding(ssboSet, 1, clipBuf, m_SdfClipRing->GetFrameOffset(frameIdx), clipBytes);
            }
            m_Device->UpdateStorageBufferBinding(ssboSet, 2, drawOrderBuf, m_SdfDrawOrderRing->GetFrameOffset(frameIdx),
                                                 drawCount * sizeof(uint32_t));
            const size_t transformBytes =
                std::max<size_t>(1, m_TransformAllocator.GetTotalSlots()) * sizeof(UI::UITransformSlot);
            m_Device->UpdateStorageBufferBinding(ssboSet, 3, transformBuf, m_SdfTransformRing->GetFrameOffset(frameIdx),
                                                 transformBytes);
            ctx.Cmd->BindDescriptorSet(0, ssboSet, pipeline);

            if (m_SdfCompatProfile)
            {
                if (!m_SdfTextureRegistry)
                    return;
                for (const UI::UICompatDrawRun& run : m_SdfCompatRuns.Runs())
                {
                    if (run.Count == 0)
                        continue;
                    const uint32_t sliceStart = std::max(run.First, static_cast<uint32_t>(rangeStart));
                    const uint32_t sliceEnd = std::min(run.First + run.Count, static_cast<uint32_t>(rangeEnd));
                    if (sliceStart >= sliceEnd)
                        continue;
                    const DescriptorSetHandle texSet = m_SdfTextureRegistry->GetDrawRunSet(run);
                    if (!texSet.IsValid())
                        continue;
                    ctx.Cmd->BindDescriptorSet(1, texSet, pipeline);
                    pc.DrawBase = sliceStart;
                    ctx.Cmd->SetConstants(0, sizeof(pc), &pc);
                    ctx.Cmd->Draw(6u, sliceEnd - sliceStart, 0u, 0u);
                }
                return;
            }

            pc.DrawBase = static_cast<uint32_t>(rangeStart);
            ctx.Cmd->SetConstants(0, sizeof(pc), &pc);
            if (m_SdfTextureRegistry)
            {
                DescriptorSetHandle texSet = m_SdfTextureRegistry->GetFrameSet();
                if (texSet.IsValid())
                    ctx.Cmd->BindDescriptorSet(1, texSet, pipeline);
            }
            ctx.Cmd->Draw(6u, static_cast<uint32_t>(rangeEnd - rangeStart), 0u, 0u);
        };

        auto declareSsboReads = [&](RenderGraph::RGPassBuilder& p)
        {
            if (primBuf.IsValid())
                p.Read(frame.ImportExternalBuffer("UISdfPrims", primBuf), RenderGraph::RGBufferRead::Storage);
            if (clipBuf.IsValid())
                p.Read(frame.ImportExternalBuffer("UISdfClips", clipBuf), RenderGraph::RGBufferRead::Storage);
            if (drawOrderBuf.IsValid())
                p.Read(frame.ImportExternalBuffer("UISdfDrawOrder", drawOrderBuf), RenderGraph::RGBufferRead::Storage);
            if (transformBuf.IsValid())
                p.Read(frame.ImportExternalBuffer("UISdfTransforms", transformBuf), RenderGraph::RGBufferRead::Storage);
            for (size_t index = 0; index < resolvedCount; ++index)
                p.Read(RenderGraph::RGTexture{m_SdfResolvedRGBindings[resolvedStart + index].TexId},
                       RenderGraph::RGTextureRead::Sampled);
        };

        // Pass 1: everything strictly behind the first backdrop-filter element.
        frame.AddPass(
            "UI Overlay PreBackdrop", static_cast<int32_t>(PassPhase::kUI),
            [&](RenderGraph::RGPassBuilder& p)
            {
                RenderGraph::RGAttachmentOps ops{};
                ops.Load = loadOp;
                ops.Store = RenderGraph::RGStoreOp::Store;
                ops.Clear.Color = ColorLinear(0.0f, 0.0f, 0.0f, 1.0f);
                p.AttachColor(0, target, ops);
                declareSsboReads(p);
            },
            [executeSlice, firstBackdropDrawIdx](RenderGraph::RGContext& ctx)
            {
                executeSlice(ctx, 0, firstBackdropDrawIdx, RenderGraph::RGTexture{}, true);
            });

        // Safari/CoreAnimation-style pipeline: anti-aliased downsample pyramid ->
        // true analytical bilinear-paired separable Gaussian H/V -> tent upsample ->
        // vibrancy saturate() + linear->sRGB encode with 1-LSB triangular dither.
        const float sigmaPhys = maxBackdropBlurRadius * std::max(m_ContentScale, 1.0f);
        uint32_t downSteps = 1u;
        if (sigmaPhys > 18.0f)
            downSteps = 3u;
        else if (sigmaPhys > 6.0f)
            downSteps = 2u;

        std::vector<std::pair<uint32_t, uint32_t>> mipSizes;
        uint32_t curW = fd.TargetW;
        uint32_t curH = fd.TargetH;
        for (uint32_t i = 0; i < downSteps; ++i)
        {
            const uint32_t nw = std::max(1u, curW / 2u);
            const uint32_t nh = std::max(1u, curH / 2u);
            if (i > 0u && std::min(nw, nh) < 4u)
                break;
            mipSizes.push_back({nw, nh});
            curW = nw;
            curH = nh;
        }
        const uint32_t actualSteps = static_cast<uint32_t>(mipSizes.size());
        const float downFactor = static_cast<float>(1u << actualSteps);
        const float sigmaLocal = std::clamp(sigmaPhys / downFactor, 0.25f, 6.0f);

        auto createBlurTex = [&](const char* name, uint32_t w, uint32_t h) -> RenderGraph::RGTexture
        {
            TextureDesc blurDesc{};
            blurDesc.width = w;
            blurDesc.height = h;
            blurDesc.depth = 1;
            blurDesc.mipLevels = 1;
            blurDesc.arrayLayers = 1;
            blurDesc.sampleCount = 1;
            blurDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
            blurDesc.usage = static_cast<uint32_t>(TextureUsage::ShaderResource) |
                             static_cast<uint32_t>(TextureUsage::UnorderedAccess);
            blurDesc.debugName = name;
            return frame.CreateTexture(name, blurDesc);
        };

        struct BackdropBlurPC
        {
            Mathematics::Vector2 InvSrcSize;
            Mathematics::Vector2 InvDestSize;
            float Param;
            float Saturate;
            uint32_t Flags;
            uint32_t Pad0;
        };
        static_assert(sizeof(BackdropBlurPC) == 32u, "BackdropBlurPC must match ui_backdrop_blur.comp");

        auto recordBlurPass = [this](RenderGraph::RGContext& ctx,
                                     RenderGraph::RGTexture src, uint32_t srcW, uint32_t srcH,
                                     RenderGraph::RGTexture dst, uint32_t dstW, uint32_t dstH,
                                     float param, float saturate, uint32_t flags)
        {
            if (!m_BackdropBlurPipelineId.IsValid())
                m_BackdropBlurPipelineId =
                    Rendering::PipelineDescTranslator::InternCompute(*m_Device, m_BackdropBlurPipelineDesc);
            const PipelineHandle pipeline = ctx.GetOrCreatePipelineVariant(m_BackdropBlurPipelineId);
            if (!pipeline.IsValid())
                return;
            const TextureHandle srcTex = ctx.GetTexture(src);
            const TextureHandle dstTex = ctx.GetTexture(dst);
            if (!srcTex.IsValid() || !dstTex.IsValid())
                return;

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_BackdropBlurSetLayout;
            dsDesc.debugName = "UIBackdropBlur_Set";
            dsDesc.transient = true;
            DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;
            m_Device->UpdateImageBinding(ds, 0, srcTex);
            m_Device->UpdateSamplerBinding(ds, 1, m_SamplerClamp);
            m_Device->UpdateStorageImageBinding(ds, 2, dstTex);

            BackdropBlurPC blurPC{};
            blurPC.InvSrcSize = Mathematics::Vector2(1.0f / static_cast<float>(srcW),
                                                     1.0f / static_cast<float>(srcH));
            blurPC.InvDestSize = Mathematics::Vector2(1.0f / static_cast<float>(dstW),
                                                      1.0f / static_cast<float>(dstH));
            blurPC.Param = param;
            blurPC.Saturate = saturate;
            blurPC.Flags = flags;

            ctx.Cmd->SetPipeline(pipeline);
            ctx.Cmd->BindDescriptorSet(0, ds, pipeline);
            ctx.Cmd->SetConstants(0, sizeof(blurPC), &blurPC);
            ctx.Cmd->Dispatch((dstW + 7u) / 8u, (dstH + 7u) / 8u, 1u);
        };

        static constexpr const char* kDownNames[] = {
            "UI Backdrop Down 0", "UI Backdrop Down 1", "UI Backdrop Down 2"};
        static constexpr const char* kUpNames[] = {
            "UI Backdrop Up 0", "UI Backdrop Up 1", "UI Backdrop Up 2"};

        // 1. Anti-aliased 2x downsample pyramid (decode sRGB -> linear on step 0).
        std::vector<RenderGraph::RGTexture> downMips;
        downMips.reserve(actualSteps);
        for (uint32_t i = 0; i < actualSteps; ++i)
            downMips.push_back(createBlurTex(kDownNames[i], mipSizes[i].first, mipSizes[i].second));

        for (uint32_t i = 0; i < actualSteps; ++i)
        {
            const RenderGraph::RGTexture src = (i == 0u) ? target : downMips[i - 1u];
            const uint32_t srcW = (i == 0u) ? fd.TargetW : mipSizes[i - 1u].first;
            const uint32_t srcH = (i == 0u) ? fd.TargetH : mipSizes[i - 1u].second;
            const RenderGraph::RGTexture dst = downMips[i];
            const uint32_t dstW = mipSizes[i].first;
            const uint32_t dstH = mipSizes[i].second;
            const uint32_t flags = (i == 0u && blendEncoded) ? 4u : 0u; // mode 0 + optional decode

            frame.AddComputePass(
                kDownNames[i], static_cast<int32_t>(PassPhase::kUI),
                [src, dst](RenderGraph::RGPassBuilder& p)
                {
                    p.Read(src, RenderGraph::RGTextureRead::Sampled);
                    p.Write(dst, RenderGraph::RGTextureWrite::Storage);
                },
                [recordBlurPass, src, srcW, srcH, dst, dstW, dstH, flags](RenderGraph::RGContext& ctx)
                {
                    recordBlurPass(ctx, src, srcW, srcH, dst, dstW, dstH, 1.0f, 1.0f, flags);
                });
        }

        const uint32_t gaussW = mipSizes.back().first;
        const uint32_t gaussH = mipSizes.back().second;
        const RenderGraph::RGTexture gaussSrc = downMips.back();
        const RenderGraph::RGTexture gaussTemp = createBlurTex("UI Backdrop Gauss Temp", gaussW, gaussH);
        const bool gaussIsFinal = (actualSteps == 1u);
        const RenderGraph::RGTexture gaussOut = createBlurTex(
            gaussIsFinal ? "UI Backdrop Blur Final" : "UI Backdrop Gauss Out", gaussW, gaussH);

        // 2. Analytical separable Gaussian H & V (skipped when blur radius == 0, saturate-only).
        const uint32_t exitFlags = 8u | (blendEncoded ? 16u : 0u);
        if (sigmaPhys > 0.5f)
        {
            frame.AddComputePass(
                "UI Backdrop Gauss H", static_cast<int32_t>(PassPhase::kUI),
                [gaussSrc, gaussTemp](RenderGraph::RGPassBuilder& p)
                {
                    p.Read(gaussSrc, RenderGraph::RGTextureRead::Sampled);
                    p.Write(gaussTemp, RenderGraph::RGTextureWrite::Storage);
                },
                [recordBlurPass, gaussSrc, gaussTemp, gaussW, gaussH, sigmaLocal](RenderGraph::RGContext& ctx)
                {
                    recordBlurPass(ctx, gaussSrc, gaussW, gaussH, gaussTemp, gaussW, gaussH,
                                   sigmaLocal, 1.0f, 1u);
                });

            const uint32_t vFlags = 2u | (gaussIsFinal ? exitFlags : 0u);
            frame.AddComputePass(
                gaussIsFinal ? "UI Backdrop Blur Final" : "UI Backdrop Gauss V",
                static_cast<int32_t>(PassPhase::kUI),
                [gaussTemp, gaussOut](RenderGraph::RGPassBuilder& p)
                {
                    p.Read(gaussTemp, RenderGraph::RGTextureRead::Sampled);
                    p.Write(gaussOut, RenderGraph::RGTextureWrite::Storage);
                },
                [recordBlurPass, gaussTemp, gaussOut, gaussW, gaussH, sigmaLocal, backdropSaturate, vFlags](
                    RenderGraph::RGContext& ctx)
                {
                    recordBlurPass(ctx, gaussTemp, gaussW, gaussH, gaussOut, gaussW, gaussH,
                                   sigmaLocal, backdropSaturate, vFlags);
                });
        }
        else
        {
            const uint32_t copyFlags = 0u | (gaussIsFinal ? exitFlags : 0u);
            frame.AddComputePass(
                gaussIsFinal ? "UI Backdrop Blur Final" : "UI Backdrop Copy",
                static_cast<int32_t>(PassPhase::kUI),
                [gaussSrc, gaussOut](RenderGraph::RGPassBuilder& p)
                {
                    p.Read(gaussSrc, RenderGraph::RGTextureRead::Sampled);
                    p.Write(gaussOut, RenderGraph::RGTextureWrite::Storage);
                },
                [recordBlurPass, gaussSrc, gaussOut, gaussW, gaussH, backdropSaturate, copyFlags](
                    RenderGraph::RGContext& ctx)
                {
                    recordBlurPass(ctx, gaussSrc, gaussW, gaussH, gaussOut, gaussW, gaussH,
                                   0.0f, backdropSaturate, copyFlags);
                });
        }

        // 3. Tent upsample back to half-res, applying saturate() + dither on the final pass.
        RenderGraph::RGTexture curSrc = gaussOut;
        uint32_t curSrcW = gaussW;
        uint32_t curSrcH = gaussH;
        RenderGraph::RGTexture blurFinal = gaussOut;

        for (int32_t level = static_cast<int32_t>(actualSteps) - 2; level >= 0; --level)
        {
            const bool isLast = (level == 0);
            const uint32_t dstW = mipSizes[static_cast<size_t>(level)].first;
            const uint32_t dstH = mipSizes[static_cast<size_t>(level)].second;
            const char* passName = isLast ? "UI Backdrop Blur Final" : kUpNames[level];
            const RenderGraph::RGTexture dst = createBlurTex(passName, dstW, dstH);
            const uint32_t flags = 3u | (isLast ? exitFlags : 0u);

            frame.AddComputePass(
                passName, static_cast<int32_t>(PassPhase::kUI),
                [curSrc, dst](RenderGraph::RGPassBuilder& p)
                {
                    p.Read(curSrc, RenderGraph::RGTextureRead::Sampled);
                    p.Write(dst, RenderGraph::RGTextureWrite::Storage);
                },
                [recordBlurPass, curSrc, curSrcW, curSrcH, dst, dstW, dstH, backdropSaturate, flags](
                    RenderGraph::RGContext& ctx)
                {
                    recordBlurPass(ctx, curSrc, curSrcW, curSrcH, dst, dstW, dstH,
                                   0.75f, backdropSaturate, flags);
                });

            curSrc = dst;
            curSrcW = dstW;
            curSrcH = dstH;
            if (isLast)
                blurFinal = dst;
        }

        // Pass 4: backdrop-filter elements and everything drawn on top of them.
        const size_t drawCount = fd.DrawCount;
        frame.AddPass(
            "UI Overlay PostBackdrop", static_cast<int32_t>(PassPhase::kUI),
            [&](RenderGraph::RGPassBuilder& p)
            {
                RenderGraph::RGAttachmentOps ops{};
                ops.Load = RenderGraph::RGLoadOp::Load;
                ops.Store = RenderGraph::RGStoreOp::Store;
                p.AttachColor(0, target, ops);
                p.Read(blurFinal, RenderGraph::RGTextureRead::Sampled);
                declareSsboReads(p);
            },
            [executeSlice, firstBackdropDrawIdx, drawCount, blurFinal](RenderGraph::RGContext& ctx)
            {
                executeSlice(ctx, firstBackdropDrawIdx, drawCount, blurFinal, false);
            });

        return true;
    }

    frame.AddPass(
        hudRaster.DirtyRects.empty() ? "UI Overlay" : "UI Overlay partial", static_cast<int32_t>(PassPhase::kUI),
        [&](RenderGraph::RGPassBuilder& p)
        {
            // Load-op is caller-chosen. Clear when the UI owns/initializes the
            // target (backbuffer direct-attach, or the FinalLinear transient —
            // the editor chrome path; Clear is the import contract there). Load
            // when compositing the UI OVER existing content (a game HUD over the
            // scene's FinalColor). The clear color below is ignored under Load.
            RenderGraph::RGAttachmentOps ops{};
            ops.Load = loadOp;
            ops.Store = RenderGraph::RGStoreOp::Store;
            ops.Clear.Color = ColorLinear(0.0f, 0.0f, 0.0f, 1.0f);
            if (hudRaster.Cache.IsValid())
                m_HudRasterCache->DeclareFill(frame, p, hudRaster);
            else
                p.AttachColor(0, target, ops);

            if (opaqueDepth.IsValid())
            {
                RenderGraph::RGAttachmentOps depthOps{};
                depthOps.Load = RenderGraph::RGLoadOp::Clear;
                depthOps.Store = RenderGraph::RGStoreOp::DontCare;
                depthOps.Clear.Depth = ReverseZ::kClearFar;
                p.AttachDepth(opaqueDepth, depthOps);
                p.Read(frame.ImportExternalBuffer("UISdfOpaque", opaqueBuf),
                       RenderGraph::RGBufferRead::Storage);
            }

            // SSBO reads (ring buffers rotate per device frame; the import
            // dedups by physical so repeat declares are id-stable).
            if (primBuf.IsValid())
                p.Read(frame.ImportExternalBuffer("UISdfPrims", primBuf),
                       RenderGraph::RGBufferRead::Storage);
            if (clipBuf.IsValid())
                p.Read(frame.ImportExternalBuffer("UISdfClips", clipBuf),
                       RenderGraph::RGBufferRead::Storage);
            if (drawOrderBuf.IsValid())
                p.Read(frame.ImportExternalBuffer("UISdfDrawOrder", drawOrderBuf),
                       RenderGraph::RGBufferRead::Storage);
            if (transformBuf.IsValid())
                p.Read(frame.ImportExternalBuffer("UISdfTransforms", transformBuf),
                       RenderGraph::RGBufferRead::Storage);

            // One sampled read per resolved deferred binding — this IS the
            // barrier that orders the producers (scene/game pipelines) before
            // the UI samples them; in the hybrid era that ordering came from
            // executing the RenderGraph frame before the old graph compiled.
            for (size_t index = 0; index < resolvedCount; ++index)
                p.Read(RenderGraph::RGTexture{m_SdfResolvedRGBindings[resolvedStart + index].TexId},
                       RenderGraph::RGTextureRead::Sampled);
        },
        [this, resolvedStart, resolvedCount, resolvedFrame, primBuf, clipBuf, drawOrderBuf, transformBuf, uploadsOk,
         outputEncoding, subpixelActive, blendEncoded, textCoverage, opaqueBuf, opaqueCount, hudRaster,
         opaquePrePass = opaqueDepth.IsValid()](RenderGraph::RGContext& ctx)
        {
            // Slot updates run even on draw-skipped frames: the published
            // producers rendered this frame, and the registry slots must
            // track the current physicals for the NEXT drawn frame.
            if (m_SdfTextureRegistry)
            {
                assert(m_SdfResolvedRGBindingsFrame.Frame == resolvedFrame.Frame &&
                       m_SdfResolvedRGBindingsFrame.FrameIndex == resolvedFrame.FrameIndex &&
                       "RenderRG execute ran after another frame cleared resolved bindings");
                assert(resolvedStart + resolvedCount <= m_SdfResolvedRGBindings.size() &&
                       "RenderRG resolved binding range exceeds retained buffer");
                (void)resolvedFrame;
                const size_t resolvedEnd = resolvedStart + resolvedCount;
                for (size_t index = resolvedStart; index < resolvedEnd; ++index)
                {
                    const ResolvedRGTextureBinding& binding = m_SdfResolvedRGBindings[index];
                    const TextureHandle physical = ctx.GetTexture(RenderGraph::RGTexture{binding.TexId});
                    if (physical.IsValid())
                        m_SdfTextureRegistry->UpdateSlot(binding.Reservation, physical);
                }
            }
            const size_t drawCount = m_DrawOrder.size();
            if (!uploadsOk || drawCount == 0)
                return;
            const size_t totalSlots = m_PrimitiveAllocator.GetTotalSlots();
            if (totalSlots == 0)
                return;

            const uint32_t frameIdx = m_Device->GetFrameIndex();

            // The paper-white / black-lift constants stay device-derived: they
            // parameterize the lift's STRENGTH for a target whose declared
            // space enables it; the target space alone decides WHETHER the
            // lift runs.
            const auto hdrState = m_Device->GetHdrOutputState();

            // Encoded declaration without the staged variant: skip the draws
            // (the attachment clear above already ran). Falling back to the
            // linear pipeline here would be a wrong-SPACE render, which is
            // strictly worse than missing content.
            if (blendEncoded && !m_SdfEncodedVariantAvailable)
                return;

            // A pass with no depth attachment takes a pipeline with no depth state.
            Rendering::GraphicsPipelineId& pipelineId =
                opaquePrePass
                    ? m_SdfPipelineIdOverPrePass[(blendEncoded ? 2u : 0u) + (subpixelActive ? 1u : 0u)]
                : blendEncoded
                    ? (subpixelActive ? m_SdfPipelineIdSubpixelEncoded : m_SdfPipelineIdEncoded)
                    : (subpixelActive ? m_SdfPipelineIdSubpixel : m_SdfPipelineId);
            if (!pipelineId.IsValid())
            {
                Rendering::PipelineDesc& pipelineDesc =
                    blendEncoded ? (subpixelActive ? m_SdfPipelineDescSubpixelEncoded
                                                   : m_SdfPipelineDescEncoded)
                                 : (subpixelActive ? m_SdfPipelineDescSubpixel : m_SdfPipelineDesc);
                pipelineDesc.debugName =
                    blendEncoded ? (subpixelActive ? "UI_SDF_Subpixel_Encoded" : "UI_SDF_Encoded")
                                 : (subpixelActive ? "UI_SDF_Subpixel" : "UI_SDF");
                pipelineId = Rendering::PipelineDescTranslator::InternGraphics(
                    *m_Device, opaquePrePass ? OverPrePassDepth(pipelineDesc) : pipelineDesc);
            }
            const PipelineHandle pipeline = ctx.GetOrCreatePipelineVariant(pipelineId);
            if (!pipeline.IsValid())
                return;
            ctx.Cmd->SetPipeline(pipeline);

            uint32_t w = m_LastLayoutWidth;
            uint32_t h = m_LastLayoutHeight;
            if (w == 0 || h == 0)
                m_Device->GetSwapchainSize(w, h);

            ctx.Cmd->SetViewport(0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h));
            ctx.Cmd->SetScissor(0, 0, w, h);

            // Verbatim twin of the old arm's push-constant block — the
            // single-OETF invariant lives here (outputEncoding/paperWhite/
            // blackLift drive LINEAR-space compositing; no encode).
            SdfPushConstants pc{};
            pc.TargetSize[0] = static_cast<float>(w);
            pc.TargetSize[1] = static_cast<float>(h);
            pc.TimeSeconds = m_Time;
            // Read per frame rather than cached, so changing the OS caret
            // setting takes effect without restarting the editor. This is a
            // win32k transition, not a shared-memory read like GetTickCount —
            // roughly two orders of magnitude dearer — but at sub-microsecond
            // cost once per frame it sits far below a frame's noise floor.
            pc.CaretPhaseTogglesPerSecond =
                UI::CaretPhaseTogglesPerSecond(Platform::GetCaretBlinkHalfPeriod());
            pc.TextContrast = textCoverage.Contrast;
            pc.TextBlendGamma = textCoverage.BlendGamma;
            pc.TextBlendSpaceEncoded = textCoverage.BlendSpaceEncoded;
            pc.EdgeSoftness = std::max(0.01f, m_TextSmoothingGamma);
            pc.OutputEncoding = outputEncoding;
            const float deviceWhite =
                std::clamp(hdrState.staticMetadata.paperWhiteNits, kHdrPaperWhiteFloorNits, 1000.0f);
            pc.PaperWhiteNits = m_HdrUiPaperWhiteNits > 0.0f
                ? std::clamp(m_HdrUiPaperWhiteNits, 40.0f, 350.0f)
                : deviceWhite;
            pc.DeviceWhiteNits = deviceWhite;
            // Auto (< 0): in HDR modes, lift by the display's black floor so
            // dark chrome sits at the darkest level the panel can actually
            // show — effectively 0 on OLED, the backlight floor on LCD.
            pc.BlackLiftNits = m_HdrUiBlackLiftNits >= 0.0f
                ? m_HdrUiBlackLiftNits
                : (pc.OutputEncoding >= 2
                       ? std::clamp(hdrState.staticMetadata.minMasteringLuminance,
                                    kHdrUiBlackLiftMinNits, kHdrUiBlackLiftMaxNits)
                       : 0.0f);
            if (!primBuf.IsValid() || !drawOrderBuf.IsValid() || !transformBuf.IsValid())
                return;

            if (opaquePrePass)
            {
                RecordSdfOpaquePrePass(ctx, pc, opaqueBuf, opaqueCount, blendEncoded);
                ctx.Cmd->SetPipeline(pipeline);
            }

            // A partial fill puts its dirty rects back to the clear value first.
            if (!hudRaster.DirtyRects.empty())
            {
                if (!m_HudRasterCache->RecordDirtyClear(ctx, hudRaster, m_SamplerNearestClamp, w, h))
                    return;
                ctx.Cmd->SetPipeline(pipeline);
                ctx.Cmd->SetViewport(0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h));
            }
            // The whole draw list, once per scissor rect. Dirty rects are
            // disjoint and the list keeps its order, so each pixel inside them
            // sees exactly the fragments of an unscissored draw.
            const Mathematics::RectInt wholeTarget{0, 0, static_cast<int32_t>(w), static_cast<int32_t>(h)};
            const std::span<const Mathematics::RectInt> scissors =
                hudRaster.DirtyRects.empty() ? std::span(&wholeTarget, 1) : std::span(hudRaster.DirtyRects);

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_SdfSsboSetLayout;
            dsDesc.debugName = "UISdf_SSBO_Set";
            dsDesc.transient = true;
            DescriptorSetHandle ssboSet = m_Device->CreateDescriptorSet(dsDesc);
            if (!ssboSet.IsValid())
                return;

            const size_t primBytes  = totalSlots * sizeof(UI::UIPrimitive);
            const size_t primOffset = m_SdfPrimRing->GetFrameOffset(frameIdx);
            m_Device->UpdateStorageBufferBinding(ssboSet, 0, primBuf, primOffset, primBytes);

            if (clipBuf.IsValid())
            {
                const size_t clipSlots = m_ClipAllocator.GetTotalSlots();
                const size_t clipBytes = std::max(clipSlots, size_t(1)) * sizeof(UI::UIClipRect);
                const size_t clipOffset = m_SdfClipRing->GetFrameOffset(frameIdx);
                m_Device->UpdateStorageBufferBinding(ssboSet, 1, clipBuf, clipOffset, clipBytes);
            }

            const size_t drawOrderBytes  = drawCount * sizeof(uint32_t);
            const size_t drawOrderOffset = m_SdfDrawOrderRing->GetFrameOffset(frameIdx);
            m_Device->UpdateStorageBufferBinding(ssboSet, 2, drawOrderBuf, drawOrderOffset,
                                                 drawOrderBytes);

            const size_t transformBytes =
                std::max<size_t>(1, m_TransformAllocator.GetTotalSlots()) * sizeof(UI::UITransformSlot);
            const size_t transformOffset = m_SdfTransformRing->GetFrameOffset(frameIdx);
            m_Device->UpdateStorageBufferBinding(ssboSet, 3, transformBuf, transformOffset, transformBytes);

            ctx.Cmd->BindDescriptorSet(0, ssboSet, pipeline);

            // Compat profile: one draw per run, each against the bind group
            // holding exactly that run's textures, with the run's first
            // draw-order index on a push constant. Painter's order is intact —
            // runs are consecutive spans of the same list, never a reordering.
            if (m_SdfCompatProfile)
            {
                if (!m_SdfTextureRegistry)
                    return;
                bool complete = true;
                for (const Mathematics::RectInt& scissor : scissors)
                {
                    SetScissorRect(*ctx.Cmd, scissor);
                    for (const UI::UICompatDrawRun& run : m_SdfCompatRuns.Runs())
                    {
                        if (run.Count == 0)
                            continue;
                        const DescriptorSetHandle texSet = m_SdfTextureRegistry->GetDrawRunSet(run);
                        if (!texSet.IsValid())
                        {
                            complete = false;
                            continue;
                        }
                        ctx.Cmd->BindDescriptorSet(1, texSet, pipeline);
                        pc.DrawBase = run.First;
                        ctx.Cmd->SetConstants(0, sizeof(pc), &pc);
                        ctx.Cmd->Draw(/*vertexCount=*/6u,
                                      /*instanceCount=*/run.Count,
                                      /*firstVertex=*/0u,
                                      /*firstInstance=*/0u);
                    }
                }
                if (hudRaster.FillRecorded)
                    *hudRaster.FillRecorded = complete;
                return;
            }

            ctx.Cmd->SetConstants(0, sizeof(pc), &pc);

            if (m_SdfTextureRegistry)
            {
                DescriptorSetHandle texSet = m_SdfTextureRegistry->GetFrameSet();
                if (texSet.IsValid())
                    ctx.Cmd->BindDescriptorSet(1, texSet, pipeline);
                else if (hudRaster.FillRecorded)
                    return; // a raster without textures must not become the cached one
            }

            for (const Mathematics::RectInt& scissor : scissors)
            {
                SetScissorRect(*ctx.Cmd, scissor);
                ctx.Cmd->Draw(/*vertexCount=*/6u,
                              /*instanceCount=*/static_cast<uint32_t>(drawCount),
                              /*firstVertex=*/0u,
                              /*firstInstance=*/0u);
            }
            if (hudRaster.FillRecorded)
                *hudRaster.FillRecorded = true;
        });
    if (hudRaster.Cache.IsValid())
        m_HudRasterCache->DeclareComposite(frame, target, hudRaster, m_SamplerNearestClamp);
    return true;
#else
    (void)frame;
    (void)target;
    (void)targetSpace;
    return false;
#endif
}

void UIManager::RecordSdfOpaquePrePass(RenderGraph::RGContext& ctx, const SdfPushConstants& pc,
                                       BufferHandle opaqueBuf, uint32_t opaqueCount, bool blendEncoded)
{
    Rendering::GraphicsPipelineId& pipelineId =
        blendEncoded ? m_SdfOpaquePipelineIdEncoded : m_SdfOpaquePipelineId;
    if (!pipelineId.IsValid())
        pipelineId = Rendering::PipelineDescTranslator::InternGraphics(
            *m_Device, blendEncoded ? m_SdfOpaquePipelineDescEncoded : m_SdfOpaquePipelineDesc);
    // A missing pipeline leaves the depth at its clear, where the main draw
    // passes everywhere: the frame is the painter's-order frame.
    const PipelineHandle pipeline = ctx.GetOrCreatePipelineVariant(pipelineId);
    if (!pipeline.IsValid())
        return;

    DescriptorSetDesc dsDesc{};
    dsDesc.layout = m_SdfOpaqueSetLayout;
    dsDesc.debugName = "UISdf_Opaque_Set";
    dsDesc.transient = true;
    const DescriptorSetHandle opaqueSet = m_Device->CreateDescriptorSet(dsDesc);
    if (!opaqueSet.IsValid())
        return;
    m_Device->UpdateStorageBufferBinding(opaqueSet, 0, opaqueBuf,
                                         m_SdfOpaqueRing->GetFrameOffset(m_Device->GetFrameIndex()),
                                         opaqueCount * sizeof(UI::UIOpaqueInterior));

    ctx.Cmd->SetPipeline(pipeline);
    ctx.Cmd->BindDescriptorSet(0, opaqueSet, pipeline);
    ctx.Cmd->SetConstants(0, sizeof(pc), &pc);
    ctx.Cmd->Draw(/*vertexCount=*/6u, /*instanceCount=*/opaqueCount, /*firstVertex=*/0u,
                  /*firstInstance=*/0u);
}
