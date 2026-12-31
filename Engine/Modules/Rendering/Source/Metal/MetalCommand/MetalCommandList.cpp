#include "MetalCommandList.h"

#include "../MetalClearTexel.h"
#include "MetalCommandEncoding.h"
#include "../MetalCompletedHandler.h"
#include "../MetalDevice.h"
#include "../MetalMappings.h"
#include "../MetalQueryPool.h"
#include "../MetalRasterizationRateMap.h"

#include "Logger/Logger.h"
#include "Mathematics/Vector4.h"
#include "Platform/Environment.h"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstring>
#include <iterator>

namespace GameEngine
{
namespace Rendering
{

MetalCommandList::MetalCommandList(MetalDevice& device, IDevice::QueueType queue)
    : m_Device(device), m_Queue(queue), m_IndirectCount(device)
{
}

MetalCommandList::~MetalCommandList()
{
    EndActiveEncoders();
    if (m_CommandBuffer != nullptr)
    {
        m_CommandBuffer->release();
        m_CommandBuffer = nullptr;
    }
}

void MetalCommandList::Begin()
{
    if (m_IsRecording)
    {
        return;
    }
    const NS::SharedPtr<NS::AutoreleasePool> autoreleasePool = MakeCallAutoreleasePool();
    MTL::CommandQueue* queue = m_Device.GetQueue(m_Queue);
    if (queue == nullptr)
    {
        Logger::Log::Error("MetalCommandList: no command queue available");
        return;
    }
    if (m_CommandBuffer != nullptr)
    {
        m_CommandBuffer->release();
    }
    // GE_METAL_CB_ERRORS=1: attribute GPU faults to the encoder that caused
    // them (the completed-handler error then carries per-encoder info).
    static const bool kEncoderErrorInfo = Platform::EnvironmentSwitchEnabled("GE_METAL_CB_ERRORS", false);
    if (kEncoderErrorInfo)
    {
        MTL::CommandBufferDescriptor* desc = MTL::CommandBufferDescriptor::alloc()->init();
        desc->setErrorOptions(MTL::CommandBufferErrorOptionEncoderExecutionStatus);
        m_CommandBuffer = queue->commandBuffer(desc); // autoreleased
        desc->release();
    }
    else
    {
        m_CommandBuffer = queue->commandBuffer(); // autoreleased
    }
    if (m_CommandBuffer == nullptr)
    {
        Logger::Log::Error("MetalCommandList: failed to obtain MTLCommandBuffer");
        m_Device.RecordSubmissionFailure();
        return;
    }
    m_CommandBuffer->retain();
    m_IsRecording = true;
    m_CurrentPipelineHandle = PipelineHandle{};
    m_PrimitiveType = MTL::PrimitiveTypeTriangle;
    ResetDynamicRasterFromPipeline(m_DynamicRaster, nullptr);
    m_IsMeshPipeline = false;
    m_IndexBuffer = BufferHandle{};
    m_IndexMtlBuffer = nullptr;
    m_PushConstantDirtyBytes = 0;
    m_Timestamps.Reset();
    // The GPU-driven fence orders encoders within this command buffer only.
    m_GpuDrivenFenceSignaled = false;
    m_PassMayDrawIndirectCount = false;
    m_IndirectCount.BeginCommandBuffer();
}

void MetalCommandList::End()
{
    EndActiveEncoders();
    m_Timestamps.Flush();
    m_IsRecording = false;
}

bool MetalCommandList::EncodeTimelineWait(IDevice::GpuSyncToken token)
{
    if (!m_IsRecording)
        return false;
    EndActiveEncoders();
    std::lock_guard lock(m_Device.m_ResourceMutex);
    const auto* semaphore = m_Device.m_Semaphores.Get(ToGeneric(token.sem));
    if (!semaphore || !semaphore->deviceEvent)
        return false;
    m_CommandBuffer->encodeWait(semaphore->deviceEvent, token.value);
    return true;
}

bool MetalCommandList::EncodeTimelineSignal(IDevice::GpuSyncToken token)
{
    if (!m_IsRecording)
        return false;
    EndActiveEncoders();
    std::lock_guard lock(m_Device.m_ResourceMutex);
    auto* semaphore = m_Device.m_Semaphores.Get(ToGeneric(token.sem));
    if (!semaphore)
        return false;
    // This point is consumed only by GPU command buffers on this Metal
    // device. Keep it independent of the CPU-visible submission timeline.
    if (!semaphore->deviceEvent)
        semaphore->deviceEvent = m_Device.GetMTLDevice()->newEvent();
    if (!semaphore->deviceEvent)
        return false;
    m_CommandBuffer->encodeSignalEvent(semaphore->deviceEvent, token.value);
    return true;
}

void MetalCommandList::SetVisibilityResultMode(uint32_t mode, uint64_t offsetBytes)
{
    if (m_RenderEncoder == nullptr)
    {
        return;
    }
    m_RenderEncoder->setVisibilityResultMode(static_cast<MTL::VisibilityResultMode>(mode),
                                             static_cast<NS::UInteger>(offsetBytes));
}

void MetalCommandList::RecordTimestampQuery(MetalQueryPool& pool, uint32_t queryIndex,
                                            TimestampPoint point)
{
    const bool encoderOpen =
        m_RenderEncoder != nullptr || m_BlitEncoder != nullptr || m_ComputeEncoder != nullptr;
    m_Timestamps.Record(pool, queryIndex, point, encoderOpen);
}

bool MetalCommandList::TryBeginEncoderSamples(bool splitStages, MTL::CounterSampleBuffer*& outBuffer,
                                              MetalQueryPool::EncoderSampleSlots& outSlots)
{
    MetalQueryPool* pool = m_Timestamps.GetPool();
    outBuffer = pool != nullptr ? pool->GetCurrentSampleBuffer() : nullptr;
    return outBuffer != nullptr && m_Timestamps.ClaimEncoderSlots(splitStages, outSlots);
}

MTL::CommandBuffer* MetalCommandList::Detach()
{
    if (m_CommandBuffer == nullptr)
    {
        return nullptr;
    }
    EndActiveEncoders();
    m_Timestamps.Flush();
    m_IndirectCount.FinishCommandBuffer(m_CommandBuffer);
    MTL::CommandBuffer* cb = m_CommandBuffer;
    // GPU faults abort the command buffer and silently discard its writes —
    // surface them, they are otherwise invisible (no API error, no crash).
    AddCompletedHandler(cb, [](MTL::CommandBuffer* completed) {
        if (completed->status() == MTL::CommandBufferStatusError)
        {
            NS::Error* error = completed->error();
            Logger::Log::Error("MetalCommandList: command buffer '{}' failed on the GPU: {}",
                               completed->label() != nullptr ? completed->label()->utf8String() : "unnamed",
                               error != nullptr ? error->localizedDescription()->utf8String() : "unknown error");
            // With GE_METAL_CB_ERRORS=1 the error carries per-encoder fault
            // attribution (encoder label = the render-graph pass debug group).
            if (error != nullptr && error->userInfo() != nullptr)
            {
                auto* infos = static_cast<NS::Array*>(
                    error->userInfo()->object(MTL::CommandBufferEncoderInfoErrorKey));
                if (infos != nullptr)
                {
                    for (NS::UInteger i = 0; i < infos->count(); ++i)
                    {
                        auto* info = static_cast<MTL::CommandBufferEncoderInfo*>(infos->object(i));
                        if (info == nullptr || info->errorState() == MTL::CommandEncoderErrorStateCompleted)
                        {
                            continue;
                        }
                        std::string signposts;
                        if (NS::Array* posts = info->debugSignposts())
                        {
                            for (NS::UInteger p = 0; p < posts->count(); ++p)
                            {
                                if (auto* post = static_cast<NS::String*>(posts->object(p)))
                                {
                                    signposts += signposts.empty() ? "" : " > ";
                                    signposts += post->utf8String();
                                }
                            }
                        }
                        Logger::Log::Error("  encoder '{}' state={} signposts: {}",
                                           info->label() != nullptr ? info->label()->utf8String() : "unnamed",
                                           static_cast<int>(info->errorState()), signposts);
                    }
                }
            }
        }
    });
    // GE_METAL_DUMP_CB_TIMING=1: per-command-buffer GPU occupancy from the
    // free kernel/GPU timestamps — enough to localize GPU time and scheduling
    // bubbles without a full Xcode capture.
    static const bool kDumpCbTiming = Platform::EnvironmentSwitchEnabled("GE_METAL_DUMP_CB_TIMING", false);
    if (kDumpCbTiming)
    {
        AddCompletedHandler(cb, [](MTL::CommandBuffer* completed) {
            const double gpuMs = (completed->GPUEndTime() - completed->GPUStartTime()) * 1000.0;
            const double schedMs = (completed->kernelEndTime() - completed->kernelStartTime()) * 1000.0;
            Logger::Log::Warning("MetalCbTiming: '{}' gpu={:.3f}ms sched={:.3f}ms gpuStart={:.6f}",
                                 completed->label() != nullptr ? completed->label()->utf8String() : "unnamed",
                                 gpuMs, schedMs, completed->GPUStartTime());
        });
    }
    m_CommandBuffer = nullptr;
    m_IsRecording = false;
    return cb; // ownership (+1) transfers to the caller, uncommitted
}

void MetalCommandList::EndActiveEncoders()
{
    if (m_RenderEncoder != nullptr)
    {
        if (m_InRenderPass)
        {
            // A blit/compute/clear request arrived between BeginRenderPass and
            // EndRenderPass. Vulkan command buffers allow that; Metal cannot —
            // ending the encoder here would silently drop every draw recorded
            // after the interruption.
            static bool s_Logged = false;
            if (!s_Logged)
            {
                Logger::Log::Error("MetalCommandList: render encoder interrupted mid-pass — subsequent draws in "
                                   "this pass will be dropped (mid-pass blit/compute/clear)");
                s_Logged = true;
            }
        }
        EndRenderEncoder();
        m_InRenderPass = false;
        m_PassMayDrawIndirectCount = false;
    }
    if (m_BlitEncoder != nullptr)
    {
        // Residency-set path: Metal does not track device-address access, so a later encoder that
        // reads or writes this blit's destination through an address orders after the fence.
        if (m_Device.UsesResidencySet())
        {
            m_BlitEncoder->updateFence(m_Device.GpuDrivenFence());
            m_GpuDrivenFenceSignaled = true;
        }
        m_BlitEncoder->endEncoding();
        m_BlitEncoder->release();
        m_BlitEncoder = nullptr;
    }
    if (m_ComputeEncoder != nullptr)
    {
        // Residency-set path: an encoder that can write a device-address buffer signals the end of its writes,
        // so that a later encoder that reads the buffer through its address can wait for them.
        if (m_Device.UsesResidencySet() && m_ComputeEncoderTouchesDeviceAddresses)
        {
            m_ComputeEncoder->updateFence(m_Device.GpuDrivenFence());
            m_GpuDrivenFenceSignaled = true;
#if GE_DEBUG_INSTRUMENTATION
            ++m_GpuDrivenFenceUpdateCount;
#endif
        }
        m_ComputeEncoder->endEncoding();
        m_ComputeEncoder->release();
        m_ComputeEncoder = nullptr;
    }
    if (m_AccelerationStructureEncoder != nullptr)
    {
        m_AccelerationStructureEncoder->endEncoding();
        m_AccelerationStructureEncoder->release();
        m_AccelerationStructureEncoder = nullptr;
    }
    m_Timestamps.LatchEncoderEnd();
}

MTL::BlitCommandEncoder* MetalCommandList::EnsureBlitEncoder()
{
    if (m_CommandBuffer == nullptr || !m_IsRecording)
    {
        return nullptr;
    }
    m_Timestamps.MarkWork();
    if (m_BlitEncoder != nullptr)
    {
        return m_BlitEncoder;
    }
    const NS::SharedPtr<NS::AutoreleasePool> autoreleasePool = MakeCallAutoreleasePool();
    EndActiveEncoders();
    MTL::CounterSampleBuffer* sampleBuffer = nullptr;
    MetalQueryPool::EncoderSampleSlots slots;
    if (TryBeginEncoderSamples(/*splitStages=*/false, sampleBuffer, slots))
    {
        MTL::BlitPassDescriptor* bpd = MTL::BlitPassDescriptor::blitPassDescriptor(); // autoreleased
        auto* attachment = bpd->sampleBufferAttachments()->object(0);
        attachment->setSampleBuffer(sampleBuffer);
        attachment->setStartOfEncoderSampleIndex(slots.Start);
        attachment->setEndOfEncoderSampleIndex(slots.End);
        m_BlitEncoder = m_CommandBuffer->blitCommandEncoder(bpd); // autoreleased
    }
    else
    {
        m_BlitEncoder = m_CommandBuffer->blitCommandEncoder(); // autoreleased
    }
    if (m_BlitEncoder != nullptr)
    {
        m_BlitEncoder->retain();
        // Residency-set path: order this blit after earlier device-address writers and readers.
        if (m_Device.UsesResidencySet() && m_GpuDrivenFenceSignaled)
        {
            m_BlitEncoder->waitForFence(m_Device.GpuDrivenFence());
        }
    }
    return m_BlitEncoder;
}

MTL::ComputeCommandEncoder* MetalCommandList::EnsureComputeEncoder()
{
    if (m_CommandBuffer == nullptr || !m_IsRecording)
    {
        return nullptr;
    }
    m_Timestamps.MarkWork();
    if (m_ComputeEncoder != nullptr)
    {
        return m_ComputeEncoder;
    }
    const NS::SharedPtr<NS::AutoreleasePool> autoreleasePool = MakeCallAutoreleasePool();
    EndActiveEncoders();
    // Any compute work may write draw records or counts.
    m_IndirectCount.InvalidateTranslation();
    MTL::CounterSampleBuffer* sampleBuffer = nullptr;
    MetalQueryPool::EncoderSampleSlots slots;
    if (TryBeginEncoderSamples(/*splitStages=*/false, sampleBuffer, slots))
    {
        MTL::ComputePassDescriptor* cpd = MTL::ComputePassDescriptor::computePassDescriptor(); // autoreleased
        auto* attachment = cpd->sampleBufferAttachments()->object(0);
        attachment->setSampleBuffer(sampleBuffer);
        attachment->setStartOfEncoderSampleIndex(slots.Start);
        attachment->setEndOfEncoderSampleIndex(slots.End);
        m_ComputeEncoder = m_CommandBuffer->computeCommandEncoder(cpd); // autoreleased
    }
    else
    {
        m_ComputeEncoder = m_CommandBuffer->computeCommandEncoder(); // autoreleased
    }
    if (m_ComputeEncoder != nullptr)
    {
        m_ComputeEncoder->retain();
        if (!m_CurrentDebugEventName.empty())
        {
            m_ComputeEncoder->setLabel(NS::String::string(m_CurrentDebugEventName.c_str(), NS::UTF8StringEncoding));
        }
        ResetEncoderBindingState();
        m_ComputeEncoderTouchesDeviceAddresses = false;
        m_Device.DeclareDeviceAddressResidency(m_ComputeEncoder, m_EncoderResidents);
        // Residency-set path: order this compute after the writes of every earlier compute encoder of this
        // command buffer that signaled the fence. Metal does not track a read through an address.
        if (m_Device.UsesResidencySet() && m_GpuDrivenFenceSignaled)
        {
            m_ComputeEncoder->waitForFence(m_Device.GpuDrivenFence());
#if GE_DEBUG_INSTRUMENTATION
            ++m_ComputeGpuDrivenFenceWaitCount;
#endif
        }
    }
    return m_ComputeEncoder;
}

MTL::CommandBuffer* MetalCommandList::CommandBufferForExternalEncoding()
{
    if (m_CommandBuffer == nullptr || !m_IsRecording)
    {
        return nullptr;
    }
    m_Timestamps.MarkWork();
    EndActiveEncoders();
    return m_CommandBuffer;
}

MTL::AccelerationStructureCommandEncoder* MetalCommandList::EnsureAccelerationStructureEncoder()
{
    if (m_CommandBuffer == nullptr || !m_IsRecording)
    {
        return nullptr;
    }
    m_Timestamps.MarkWork();
    if (m_AccelerationStructureEncoder != nullptr)
    {
        return m_AccelerationStructureEncoder;
    }
    const NS::SharedPtr<NS::AutoreleasePool> autoreleasePool = MakeCallAutoreleasePool();
    EndActiveEncoders();
    m_AccelerationStructureEncoder = m_CommandBuffer->accelerationStructureCommandEncoder(); // autoreleased
    if (m_AccelerationStructureEncoder != nullptr)
    {
        m_AccelerationStructureEncoder->retain();
        if (!m_CurrentDebugEventName.empty())
        {
            m_AccelerationStructureEncoder->setLabel(
                NS::String::string(m_CurrentDebugEventName.c_str(), NS::UTF8StringEncoding));
        }
    }
    return m_AccelerationStructureEncoder;
}

// ---------------------------------------------------------------------------
// Render passes
// ---------------------------------------------------------------------------

MTL::Texture* MetalCommandList::ResolveAttachmentTexture(TextureHandle handle, bool useView,
                                                         const TextureViewDesc& viewDesc)
{
    MetalTexture* tex = m_Device.GetMetalTexture(handle);
    if (tex == nullptr || tex->texture == nullptr)
    {
        return nullptr;
    }
    if (!useView)
    {
        return tex->texture;
    }
    const uint32_t levelCount = viewDesc.levelCount != 0 ? viewDesc.levelCount : 1;
    const uint32_t layerCount = viewDesc.layerCount != 0 ? viewDesc.layerCount : 1;
    MTL::PixelFormat format = viewDesc.formatOverride != 0
                                  ? MetalMappings::ToMTLPixelFormat(static_cast<TextureFormat>(viewDesc.formatOverride))
                                  : tex->texture->pixelFormat();
    MTL::TextureType type = layerCount > 1 ? MTL::TextureType2DArray : MTL::TextureType2D;
    if (tex->sampleCount > 1)
    {
        type = MTL::TextureType2DMultisample;
    }
    MTL::Texture* view = m_Device.GetOrCreateAttachmentView(handle, format, type, NS::Range(viewDesc.baseMip, levelCount),
                                                            NS::Range(viewDesc.baseLayer, layerCount));
    if (view == nullptr)
    {
        // A null view drops the attachment: its layer is not cleared or written, and reverse-Z reads it as
        // 1.0 (fully occluding). The usual cause is a texture with no PixelFormatView usage; fix it at creation.
        Logger::Log::Warning(
            "MetalCommandList: newTextureView failed (mip {}+{}, layer {}+{}, fmt {}) — "
            "attachment dropped; the texture likely lacks PixelFormatView usage",
            viewDesc.baseMip, levelCount, viewDesc.baseLayer, layerCount,
            static_cast<int>(format));
    }
    return view;
}

void MetalCommandList::BeginRenderPass(const RenderPassDesc& desc)
{
    if (m_CommandBuffer == nullptr || !m_IsRecording)
    {
        return;
    }
    const NS::SharedPtr<NS::AutoreleasePool> autoreleasePool = MakeCallAutoreleasePool();
    EndActiveEncoders();

    MTL::RenderPassDescriptor* rpd = MTL::RenderPassDescriptor::alloc()->init();

    m_PassTargets = ConfigureRenderPassAttachments(m_Device, desc, rpd->colorAttachments(), rpd->depthAttachment(),
                                                   rpd->stencilAttachment());
    if (desc.rasterizationRateMap != nullptr)
    {
        if (MTL::RasterizationRateMap* rateMap =
                static_cast<const MetalRasterizationRateMap*>(desc.rasterizationRateMap)->GetMTLMap())
        {
            rpd->setRasterizationRateMap(rateMap);
            // Metal VRR viewports and scissor rects are expressed in logical screen coordinates.
            m_PassTargets.Width = std::max(1u, desc.rasterizationRateMap->ScreenWidth());
            m_PassTargets.Height = std::max(1u, desc.rasterizationRateMap->ScreenHeight());
        }
    }

    // GE_METAL_DUMP_PASSES=1: log the color target count and the depth state (clear, load, store) of each render pass.
    static const bool kDumpPasses = Platform::EnvironmentSwitchEnabled("GE_METAL_DUMP_PASSES", false);
    if (kDumpPasses)
    {
        Logger::Log::Warning(
            "MetalPass: colors={} depth={} readOnly={} clearDepth={} clearVal={} loadOp={} storeOp={}",
            desc.colorTargetCount, desc.depthTarget.IsValid(), desc.depthReadOnly, desc.clearDepth,
            desc.clearDepthValue, static_cast<int>(desc.depthLoadOp), static_cast<int>(desc.depthStoreOp));
    }

    {
        // Sample all four stage boundaries. Apple GPUs schedule the vertex (tiling) and fragment stages of one
        // encoder apart, so one vertex-start..fragment-end span would bill the pass for the wait between them.
        MTL::CounterSampleBuffer* sampleBuffer = nullptr;
        MetalQueryPool::EncoderSampleSlots slots;
        if (TryBeginEncoderSamples(/*splitStages=*/true, sampleBuffer, slots))
        {
            auto* attachment = rpd->sampleBufferAttachments()->object(0);
            attachment->setSampleBuffer(sampleBuffer);
            attachment->setStartOfVertexSampleIndex(slots.Start);
            attachment->setEndOfVertexSampleIndex(slots.FirstStageEnd);
            attachment->setStartOfFragmentSampleIndex(slots.SecondStageBegin);
            attachment->setEndOfFragmentSampleIndex(slots.End);
        }
    }

    // Attach the query pool's per-frame visibility-result buffer so occlusion
    // queries issued during this pass have a destination. Cheap pointer set;
    // nothing is written unless a draw runs under setVisibilityResultMode.
    if (IQueryPool* qp = m_Device.GetQueryPool())
    {
        if (MTL::Buffer* vb = static_cast<MetalQueryPool*>(qp)->GetCurrentVisibilityBuffer())
        {
            rpd->setVisibilityResultBuffer(vb);
        }
    }

    // Encoded ahead of the render encoder: the pass's DrawIndexedIndirectCount
    // commands come from it. It reads the draw records, so it orders after
    // device-address writers the way a render pass does (below). Passes that
    // read no indirect arguments skip it.
    if (desc.mayDrawIndirectCount)
    {
        MTL::Fence* producerFence =
            m_Device.UsesResidencySet() && m_GpuDrivenFenceSignaled ? m_Device.GpuDrivenFence() : nullptr;
        m_IndirectCount.PrepareRenderPass(m_CommandBuffer, producerFence);
    }
    m_Timestamps.MarkWork();
    m_RenderEncoder = m_CommandBuffer->renderCommandEncoder(rpd); // autoreleased
    rpd->release();
    if (m_RenderEncoder == nullptr)
    {
        Logger::Log::Error("MetalCommandList: failed to create render command encoder");
        return;
    }
    m_RenderEncoder->retain();
    if (!m_CurrentDebugEventName.empty())
    {
        m_RenderEncoder->setLabel(NS::String::string(m_CurrentDebugEventName.c_str(), NS::UTF8StringEncoding));
    }
    m_InRenderPass = true;
    m_PassMayDrawIndirectCount = desc.mayDrawIndirectCount;

    ResetEncoderBindingState();
    m_Device.DeclareDeviceAddressResidency(m_RenderEncoder, m_EncoderResidents);
    // Residency-set path: order this render pass after any compute that wrote
    // BDA buffers it consumes (indirect draw args / instance data are read in
    // the vertex stage). Only waits when a compute has signalled in this CB.
    if (m_Device.UsesResidencySet() && m_GpuDrivenFenceSignaled)
    {
        m_RenderEncoder->waitForFence(m_Device.GpuDrivenFence(), MTL::RenderStageVertex);
    }

    // Reapply sticky state on the fresh encoder.
    for (uint32_t slot = 0; slot < m_VertexBuffers.size(); ++slot)
    {
        if (!m_VertexBuffers[slot].IsValid())
        {
            continue;
        }
        MetalBuffer* buf = m_Device.GetMetalBuffer(m_VertexBuffers[slot]);
        if (buf != nullptr && buf->buffer != nullptr)
        {
            m_RenderEncoder->setVertexBuffer(buf->buffer, 0, MetalVertexBufferIndex(slot));
        }
    }
    ApplyRenderState();
    ApplyPushConstants();
}

void MetalCommandList::EndRenderPass()
{
    if (m_RenderEncoder != nullptr)
    {
        EndRenderEncoder();
        m_Timestamps.LatchEncoderEnd();
    }
    m_InRenderPass = false;
    m_PassMayDrawIndirectCount = false;
}

void MetalCommandList::EndRenderEncoder()
{
    m_IndirectCount.EndRenderEncoder(m_RenderEncoder);
    m_RenderEncoder->endEncoding();
    m_RenderEncoder->release();
    m_RenderEncoder = nullptr;
}

void MetalCommandList::InvalidateIndirectCountTranslationIfWritten(const MetalBuffer* destination)
{
    if (destination != nullptr && (destination->usage & BufferUsage::Indirect) != BufferUsage::None)
    {
        m_IndirectCount.InvalidateTranslation();
    }
}

void MetalCommandList::ApplyRenderState()
{
    if (m_RenderEncoder == nullptr || !m_CurrentPipelineHandle.IsValid())
    {
        return;
    }
    const MetalPipeline* pipeline = m_Device.GetMetalPipeline(m_CurrentPipelineHandle);
    if (pipeline == nullptr || pipeline->renderPipeline == nullptr)
    {
        return;
    }
    // Sticky pipelines carry across pass boundaries (Vulkan only validates at
    // draw time); skip the reapply when the PSO was specialized for different
    // attachment formats — Metal validates at bind time. A compatible
    // SetPipeline always lands before the pass's draws.
    if (pipeline->formatKey != m_PassTargets.FormatKey)
    {
        return;
    }
    // Skip the redundant state binds when this PSO's full state is already
    // applied to the current encoder (same encoder => same pass-scoped depth/
    // format inputs, so the result is identical). Reset per encoder.
    const bool samePipeline = (m_AppliedRenderPipeline == m_CurrentPipelineHandle);
    if (samePipeline && !m_DynamicRaster.NeedsApply)
    {
        return;
    }
    if (!samePipeline)
    {
        m_RenderEncoder->setRenderPipelineState(pipeline->renderPipeline);
    }
    ApplyDynamicRasterToEncoder(m_RenderEncoder, m_Device, m_DynamicRaster, *pipeline, pipeline->fillMode, m_PassTargets);
    m_DynamicRaster.NeedsApply = false;
    m_AppliedRenderPipeline = m_CurrentPipelineHandle;
    const bool restoreMeshConstants = !m_AppliedMeshPipeline && pipeline->isMeshPipeline;
    const bool restoreObjectConstants = !m_AppliedObjectPipeline && pipeline->HasObjectShader;
    m_AppliedMeshPipeline = pipeline->isMeshPipeline;
    m_AppliedObjectPipeline = pipeline->HasObjectShader;
    if (m_AppliedMeshPipeline && !m_MeshDeviceAddressesDeclared)
    {
        m_Device.DeclareDeviceAddressResidency(m_RenderEncoder, m_EncoderMeshResidents, MTL::RenderStageMesh);
        if (m_Device.UsesResidencySet() && m_GpuDrivenFenceSignaled)
            m_RenderEncoder->waitForFence(m_Device.GpuDrivenFence(), MTL::RenderStageMesh);
        m_MeshDeviceAddressesDeclared = true;
    }
    if (m_AppliedObjectPipeline && !m_ObjectDeviceAddressesDeclared)
    {
        m_Device.DeclareDeviceAddressResidency(m_RenderEncoder, m_EncoderObjectResidents, MTL::RenderStageObject);
        if (m_Device.UsesResidencySet() && m_GpuDrivenFenceSignaled)
            m_RenderEncoder->waitForFence(m_Device.GpuDrivenFence(), MTL::RenderStageObject);
        m_ObjectDeviceAddressesDeclared = true;
    }
    if (restoreMeshConstants || restoreObjectConstants)
    {
        for (uint32_t set = 0; set < kMaxDescriptorSets; ++set)
        {
            const DescriptorSetHandle handle = m_EncoderBoundSets[set].Handle;
            if (!handle.IsValid())
                continue;
            uint64_t residentsVersion = 0;
            MetalDescriptorSet* ds = m_Device.GetMetalDescriptorSetAndResidentsVersion(handle, residentsVersion);
            if (ds == nullptr || ds->argumentBuffer == nullptr)
                continue;
            if (ds->residentsDirty)
                ds->RebuildCompactResidents();
            if (restoreMeshConstants)
            {
                m_ScratchReadResidents.clear();
                m_ScratchWriteResidents.clear();
                BindMeshDescriptorSet(set, *ds);
            }
            if (restoreObjectConstants)
            {
                m_ScratchReadResidents.clear();
                m_ScratchWriteResidents.clear();
                BindObjectDescriptorSet(set, *ds);
            }
        }
        ApplyPushConstants();
    }
}

void MetalCommandList::ApplyPushConstants()
{
    if (m_PushConstantDirtyBytes == 0)
    {
        return;
    }
    if (m_RenderEncoder != nullptr)
    {
        m_RenderEncoder->setVertexBytes(m_PushConstantData.data(), m_PushConstantDirtyBytes, kPushConstantBufferIndex);
        m_RenderEncoder->setFragmentBytes(m_PushConstantData.data(), m_PushConstantDirtyBytes, kPushConstantBufferIndex);
        if (m_AppliedMeshPipeline)
            m_RenderEncoder->setMeshBytes(m_PushConstantData.data(), m_PushConstantDirtyBytes, kPushConstantBufferIndex);
        if (m_AppliedObjectPipeline)
            m_RenderEncoder->setObjectBytes(m_PushConstantData.data(), m_PushConstantDirtyBytes, kPushConstantBufferIndex);
    }
    if (m_ComputeEncoder != nullptr)
    {
        m_ComputeEncoder->setBytes(m_PushConstantData.data(), m_PushConstantDirtyBytes, kPushConstantBufferIndex);
    }
}

// ---------------------------------------------------------------------------
// Pipeline + vertex state
// ---------------------------------------------------------------------------

void MetalCommandList::SetPipeline(PipelineHandle pipeline)
{
    m_CurrentPipelineHandle = pipeline;
    const MetalPipeline* mp = m_Device.GetMetalPipeline(pipeline);
    m_PrimitiveType = mp != nullptr ? mp->primitiveType : MTL::PrimitiveTypeTriangle;
    const bool hadDynamicOverride = m_DynamicRaster.Overridden;
    ResetDynamicRasterFromPipeline(m_DynamicRaster, mp);
    if (hadDynamicOverride)
    {
        m_DynamicRaster.NeedsApply = true;
    }
    m_IsMeshPipeline = mp != nullptr && mp->isMeshPipeline;
    m_FragmentSamplesTextures = mp != nullptr && mp->FragmentSamplesTextures;
    m_UsesPaddedCountedDraws = mp != nullptr && mp->UsesPaddedCountedDraws;
    if (mp == nullptr)
    {
        return;
    }
    m_MeshThreads = MTL::Size::Make(std::max(1u, mp->localSizeX), std::max(1u, mp->localSizeY),
                                    std::max(1u, mp->localSizeZ));
    m_ObjectThreads = MTL::Size::Make(std::max(1u, mp->objectLocalSizeX), std::max(1u, mp->objectLocalSizeY),
                                      std::max(1u, mp->objectLocalSizeZ));
    if (mp->type == PipelineType::Compute)
    {
        MTL::ComputeCommandEncoder* enc = EnsureComputeEncoder();
        if (enc != nullptr && mp->computePipeline != nullptr)
        {
            enc->setComputePipelineState(mp->computePipeline);
        }
        return;
    }
    ApplyRenderState();
}

void MetalCommandList::SetVertexBuffer(BufferHandle buffer, uint32_t slot)
{
    if (slot < m_VertexBuffers.size())
    {
        m_VertexBuffers[slot] = buffer;
    }
    if (m_RenderEncoder == nullptr)
    {
        // No encoder yet — the bind is reapplied when the next render pass
        // opens (Vulkan binds persist across pass boundaries; Metal's don't).
        return;
    }
    MetalBuffer* buf = m_Device.GetMetalBuffer(buffer);
    if (buf != nullptr && buf->buffer != nullptr)
    {
        // Engine slot s -> Metal buffer index 29 - s; low indices belong to
        // descriptor-set argument buffers (see MetalArgumentBufferLayout.h).
        m_RenderEncoder->setVertexBuffer(buf->buffer, 0, MetalVertexBufferIndex(slot));
    }
}

void MetalCommandList::SetIndexBuffer(BufferHandle buffer, IndexType indexType)
{
    m_IndexBuffer = buffer;
    const MetalBuffer* indexBuffer = m_Device.GetMetalBuffer(buffer);
    m_IndexMtlBuffer = indexBuffer != nullptr ? indexBuffer->buffer : nullptr;
    m_IndexType = MetalMappings::ToMTLIndexType(indexType);
}

void MetalCommandList::SetConstants(uint32_t slot, size_t size, const void* data)
{
    SetConstants(slot, 0, size, data);
}

void MetalCommandList::SetConstants(uint32_t /*slot*/, uint32_t offset, size_t size, const void* data)
{
    if (data == nullptr || offset + size > kMaxPushConstantBytes)
    {
        Logger::Log::Error("MetalCommandList::SetConstants: payload exceeds the 128-byte push constant policy");
        return;
    }
    std::memcpy(m_PushConstantData.data() + offset, data, size);
    m_PushConstantDirtyBytes = std::max(m_PushConstantDirtyBytes, static_cast<uint32_t>(offset + size));
    ApplyPushConstants();
}

bool MetalCommandList::SetPushConstantsByName(const char* rangeName, const void* data, size_t size, uint32_t offset)
{
    const MetalPipeline* pipeline = m_Device.GetMetalPipeline(m_CurrentPipelineHandle);
    if (pipeline == nullptr || rangeName == nullptr)
    {
        return false;
    }
    uint32_t rangeOffset = 0;
    if (!FindPushRangeOffset(*pipeline, rangeName, rangeOffset))
    {
        return false;
    }
    SetConstants(0, rangeOffset + offset, size, data);
    return true;
}

bool MetalCommandList::SetPushConstantsById(uint32_t rangeId, const void* data, size_t size, uint32_t offset)
{
    const MetalPipeline* pipeline = m_Device.GetMetalPipeline(m_CurrentPipelineHandle);
    if (pipeline == nullptr || rangeId >= pipeline->pushRanges.size())
    {
        return false;
    }
    const auto& range = pipeline->pushRanges[rangeId];
    SetConstants(0, range.offset + offset, size, data);
    return true;
}


void MetalCommandList::CollectDescriptorResidents(
    const MetalDescriptorSet& descriptors, FastHashMap<MTL::Resource*, MTL::ResourceUsage>& cache)
{
    m_ScratchReadResidents.clear();
    m_ScratchWriteResidents.clear();
    for (const auto& [resource, writable] : descriptors.compactResidents)
    {
        const MTL::ResourceUsage usage = writable ? (MTL::ResourceUsageRead | MTL::ResourceUsageWrite)
                                                  : MTL::ResourceUsageRead;
        auto [it, inserted] = cache.try_emplace(resource, usage);
        if (!inserted)
        {
            if ((it->second & usage) == usage)
                continue;
            it->second = static_cast<MTL::ResourceUsage>(it->second | usage);
        }
        (writable ? m_ScratchWriteResidents : m_ScratchReadResidents).push_back(resource);
    }
}

void MetalCommandList::BindMeshDescriptorSet(uint32_t set, const MetalDescriptorSet& descriptors)
{
    const BoundArgumentTable bound = set < kMaxDescriptorSets ? m_EncoderMeshBoundSets[set] : BoundArgumentTable{};
    if (bound.Buffer != descriptors.argumentBuffer)
        m_RenderEncoder->setMeshBuffer(descriptors.argumentBuffer, descriptors.argumentOffset, set);
    else if (bound.Offset != descriptors.argumentOffset)
        m_RenderEncoder->setMeshBufferOffset(descriptors.argumentOffset, set);
    if (set < kMaxDescriptorSets)
        m_EncoderMeshBoundSets[set] = {descriptors.argumentBuffer, descriptors.argumentOffset};

    CollectDescriptorResidents(descriptors, m_EncoderMeshResidents);
    if (!m_ScratchReadResidents.empty())
        m_RenderEncoder->useResources(m_ScratchReadResidents.data(), m_ScratchReadResidents.size(),
                                       MTL::ResourceUsageRead, MTL::RenderStageMesh);
    if (!m_ScratchWriteResidents.empty())
        m_RenderEncoder->useResources(m_ScratchWriteResidents.data(), m_ScratchWriteResidents.size(),
                                       MTL::ResourceUsageRead | MTL::ResourceUsageWrite, MTL::RenderStageMesh);
}

void MetalCommandList::BindObjectDescriptorSet(uint32_t set, const MetalDescriptorSet& descriptors)
{
    const BoundArgumentTable bound = set < kMaxDescriptorSets ? m_EncoderObjectBoundSets[set] : BoundArgumentTable{};
    if (bound.Buffer != descriptors.argumentBuffer)
        m_RenderEncoder->setObjectBuffer(descriptors.argumentBuffer, descriptors.argumentOffset, set);
    else if (bound.Offset != descriptors.argumentOffset)
        m_RenderEncoder->setObjectBufferOffset(descriptors.argumentOffset, set);
    if (set < kMaxDescriptorSets)
        m_EncoderObjectBoundSets[set] = {descriptors.argumentBuffer, descriptors.argumentOffset};

    CollectDescriptorResidents(descriptors, m_EncoderObjectResidents);
    if (!m_ScratchReadResidents.empty())
        m_RenderEncoder->useResources(m_ScratchReadResidents.data(), m_ScratchReadResidents.size(),
                                       MTL::ResourceUsageRead, MTL::RenderStageObject);
    if (!m_ScratchWriteResidents.empty())
        m_RenderEncoder->useResources(m_ScratchWriteResidents.data(), m_ScratchWriteResidents.size(),
                                       MTL::ResourceUsageRead | MTL::ResourceUsageWrite, MTL::RenderStageObject);
}

void MetalCommandList::BindDescriptorSet(uint32_t set, DescriptorSetHandle descriptorSet, PipelineHandle pipeline)
{
    // The stamp is read under the lookup's lock, before the rebuild: an update after the lookup leaves an older stamp in
    // the record, so the next bind walks again.
    uint64_t residentsVersion = 0;
    MetalDescriptorSet* ds = m_Device.GetMetalDescriptorSetAndResidentsVersion(descriptorSet, residentsVersion);
    if (ds != nullptr && !m_Device.GetCapabilities().supportsBindlessResources)
    {
        if (const auto* nativePipeline = m_Device.GetMetalPipeline(pipeline))
            BindDirectDescriptorSet(set, *ds, *nativePipeline);
        return;
    }
    if (ds == nullptr || ds->argumentBuffer == nullptr)
    {
        return;
    }
    if (const MetalPipeline* mp = m_Device.GetMetalPipeline(pipeline))
    {
        ValidateSetAgainstPipeline(set, *ds, *mp);
        AssertSetDeclaresShaderWrites(set, *ds, *mp);
    }

    if (ds->residentsDirty)
    {
        ds->RebuildCompactResidents();
    }

    // GE_METAL_DUMP_CAMERA=1: print the first uVP column of every uniform
    // buffer bound to set 0 in depth-touching render passes — distinguishes
    // "prepass and forward read different camera data" from shader-side
    // depth differences. Shared storage makes the bytes CPU-readable.
    static const bool kDumpCamera = Platform::EnvironmentSwitchEnabled("GE_METAL_DUMP_CAMERA", false);
    if (kDumpCamera && m_RenderEncoder != nullptr && m_PassTargets.HasDepth && set == 0)
    {
        static int s_Budget = 60;
        if (s_Budget > 0)
        {
            const uint64_t* entries = ds->entries;
            for (const MetalArgumentSlot& slot : ds->layout->Slots)
            {
                if (slot.Type != DescriptorType::UniformBuffer || slot.BufferId == MetalArgumentSlot::kUnused)
                {
                    continue;
                }
                const uint64_t address = entries[slot.BufferId];
                uint64_t offset = 0;
                MTL::Buffer* buffer = m_Device.FindBufferByGpuAddress(address, offset);
                if (buffer == nullptr || offset + 144 > buffer->length())
                {
                    continue;
                }
                Mathematics::Vector4 column{};
                std::memcpy(&column, static_cast<const uint8_t*>(buffer->contents()) + offset + 128, sizeof(column));
                Logger::Log::Warning("MetalCameraProbe: readOnly={} binding={} addr={:#x} uVPcol0=({:.9f},{:.9f},{:.9f},{:.9f})",
                                     m_PassTargets.DepthReadOnly, slot.Binding, address, column.x, column.y, column.z, column.w);
                --s_Budget;
            }
        }
    }

    // Argument buffers carry resource handles, not the resources themselves —
    // hazard tracking still applies, but residency must be declared. Both the
    // binds and the declarations persist for the encoder's lifetime, so dedup
    // per encoder and batch new declarations into single useResources calls
    // (per-draw useResource repetition was the dominant GPU cost in many-draw
    // passes: UI Overlay measured 16.6ms vs Vulkan's 2.8ms).
    if (m_RenderEncoder == nullptr && m_ComputeEncoder == nullptr)
    {
        return;
    }
    // Switching between tables in one buffer (the frame's transient sets) only
    // moves the bound offset.
    const BoundArgumentTable bound = set < kMaxDescriptorSets ? m_EncoderBoundSets[set] : BoundArgumentTable{};
    const bool sameBuffer = bound.Buffer == ds->argumentBuffer;
    const bool alreadyBound = sameBuffer && bound.Offset == ds->argumentOffset;
    // The encoder declared these residents at this slot already: a new walk finds nothing new.
    const bool residentsDeclared = alreadyBound && bound.ResidentsVersion == residentsVersion;
    m_ScratchReadResidents.clear();
    m_ScratchWriteResidents.clear();
    if (!residentsDeclared)
    {
#if GE_DEBUG_INSTRUMENTATION
        m_ResidentLookupCount += ds->compactResidents.Size();
#endif
        CollectDescriptorResidents(*ds, m_EncoderResidents);
    }

    if (m_RenderEncoder != nullptr)
    {
        if (sameBuffer && !alreadyBound)
        {
            m_RenderEncoder->setVertexBufferOffset(ds->argumentOffset, set);
            m_RenderEncoder->setFragmentBufferOffset(ds->argumentOffset, set);
        }
        else if (!sameBuffer)
        {
            m_RenderEncoder->setVertexBuffer(ds->argumentBuffer, ds->argumentOffset, set);
            m_RenderEncoder->setFragmentBuffer(ds->argumentBuffer, ds->argumentOffset, set);
        }
        // A pass that may write draw records or counts: later passes must not
        // draw from a translation encoded before it.
        if (ds->writesIndirectArguments)
        {
            m_IndirectCount.InvalidateTranslation();
        }
        constexpr MTL::RenderStages kAllStages = MTL::RenderStageVertex | MTL::RenderStageFragment;
        if (!m_ScratchReadResidents.empty())
        {
            m_RenderEncoder->useResources(m_ScratchReadResidents.data(), m_ScratchReadResidents.size(),
                                          MTL::ResourceUsageRead, kAllStages);
        }
        if (!m_ScratchWriteResidents.empty())
        {
            m_RenderEncoder->useResources(m_ScratchWriteResidents.data(), m_ScratchWriteResidents.size(),
                                          MTL::ResourceUsageRead | MTL::ResourceUsageWrite, kAllStages);
        }
        if (m_AppliedMeshPipeline)
            BindMeshDescriptorSet(set, *ds);
        if (m_AppliedObjectPipeline)
            BindObjectDescriptorSet(set, *ds);
    }
    else
    {
        if (ds->bindsDeviceAddressStorage)
        {
            m_ComputeEncoderTouchesDeviceAddresses = true;
        }
        if (sameBuffer && !alreadyBound)
        {
            m_ComputeEncoder->setBufferOffset(ds->argumentOffset, set);
        }
        else if (!sameBuffer)
        {
            m_ComputeEncoder->setBuffer(ds->argumentBuffer, ds->argumentOffset, set);
        }
        if (!m_ScratchReadResidents.empty())
        {
            m_ComputeEncoder->useResources(m_ScratchReadResidents.data(), m_ScratchReadResidents.size(),
                                           MTL::ResourceUsageRead);
        }
        if (!m_ScratchWriteResidents.empty())
        {
            m_ComputeEncoder->useResources(m_ScratchWriteResidents.data(), m_ScratchWriteResidents.size(),
                                           MTL::ResourceUsageRead | MTL::ResourceUsageWrite);
        }
    }
    if (set < kMaxDescriptorSets)
    {
        m_EncoderBoundSets[set] = {ds->argumentBuffer, ds->argumentOffset, residentsVersion, descriptorSet};
    }
}

void MetalCommandList::ResetEncoderBindingState()
{
    m_EncoderBoundSets.fill({});
    m_EncoderMeshBoundSets.fill({});
    m_EncoderObjectBoundSets.fill({});
    m_EncoderResidents.clear();
    m_EncoderMeshResidents.clear();
    m_EncoderObjectResidents.clear();
    // A fresh encoder carries no pipeline state — force the next ApplyRenderState
    // to re-apply rather than skip on a stale match.
    m_AppliedRenderPipeline = {};
    m_AppliedMeshPipeline = false;
    m_AppliedObjectPipeline = false;
    m_MeshDeviceAddressesDeclared = false;
    m_ObjectDeviceAddressesDeclared = false;
}

// ---------------------------------------------------------------------------
// Draws / dispatch
// ---------------------------------------------------------------------------

void MetalCommandList::Draw(uint32_t vertexCount, uint32_t instanceCount)
{
    Draw(vertexCount, instanceCount, 0, 0);
}

void MetalCommandList::Draw(uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance)
{
    if (m_RenderEncoder == nullptr)
    {
        return;
    }
    m_Timestamps.MarkWork();
    m_RenderEncoder->drawPrimitives(m_PrimitiveType, static_cast<NS::UInteger>(firstVertex),
                                    static_cast<NS::UInteger>(vertexCount),
                                    static_cast<NS::UInteger>(instanceCount),
                                    static_cast<NS::UInteger>(firstInstance));
}

void MetalCommandList::DrawIndexed(uint32_t indexCount, uint32_t instanceCount)
{
    DrawIndexed(indexCount, instanceCount, 0, 0, 0);
}

void MetalCommandList::DrawIndexed(uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex,
                                   int32_t vertexOffset, uint32_t firstInstance)
{
    if (m_RenderEncoder == nullptr)
    {
        return;
    }
    m_Timestamps.MarkWork();
    if (m_IndexMtlBuffer == nullptr)
    {
        Logger::Log::Error("MetalCommandList::DrawIndexed: no index buffer bound");
        return;
    }
    const size_t indexSize = (m_IndexType == MTL::IndexTypeUInt16) ? 2 : 4;
    m_RenderEncoder->drawIndexedPrimitives(m_PrimitiveType, static_cast<NS::UInteger>(indexCount), m_IndexType,
                                           m_IndexMtlBuffer,
                                           static_cast<NS::UInteger>(firstIndex * indexSize),
                                           static_cast<NS::UInteger>(instanceCount),
                                           static_cast<NS::Integer>(vertexOffset),
                                           static_cast<NS::UInteger>(firstInstance));
}

void MetalCommandList::DrawMeshTasks(uint32_t taskCount)
{
    if (m_RenderEncoder == nullptr || taskCount == 0)
    {
        return;
    }
    m_Timestamps.MarkWork();
    if (!m_IsMeshPipeline)
    {
        static bool s_Logged = false;
        if (!s_Logged)
        {
            Logger::Log::Error("MetalCommandList::DrawMeshTasks: no mesh pipeline bound");
            s_Logged = true;
        }
        return;
    }
    if (m_DynamicRaster.NeedsApply)
        ApplyRenderState();
    // taskCount object threadgroups; mesh-only pipelines use a 1-thread object
    // stage, and threads-per-mesh is the mesh shader's workgroup size.
    const MTL::Size grid = MTL::Size::Make(taskCount, 1, 1);
    m_RenderEncoder->drawMeshThreadgroups(grid, m_ObjectThreads, m_MeshThreads);
}

void MetalCommandList::DrawMeshTasksIndirect(BufferHandle argsBuffer, size_t argsOffsetBytes)
{
    if (m_RenderEncoder == nullptr || !m_Device.GetCapabilities().supportsIndirectMeshTasks)
        return;

    const MetalPipeline* pipeline = m_Device.GetMetalPipeline(m_CurrentPipelineHandle);
    if (pipeline == nullptr || !pipeline->isMeshPipeline)
        return;

    const MetalBuffer* args = m_Device.GetMetalBuffer(argsBuffer);
    constexpr size_t kArgumentBytes = 3u * sizeof(uint32_t);
    if (args == nullptr || args->buffer == nullptr ||
        (args->usage & BufferUsage::Indirect) == BufferUsage::None ||
        argsOffsetBytes % sizeof(uint32_t) != 0u ||
        argsOffsetBytes > args->size || args->size - argsOffsetBytes < kArgumentBytes)
        return;

    m_Timestamps.MarkWork();
    if (m_DynamicRaster.NeedsApply)
        ApplyRenderState();
    const MTL::Size objectThreads = MTL::Size::Make(std::max(1u, pipeline->objectLocalSizeX),
                                                    std::max(1u, pipeline->objectLocalSizeY),
                                                    std::max(1u, pipeline->objectLocalSizeZ));
    const MTL::Size meshThreads = MTL::Size::Make(std::max(1u, pipeline->localSizeX),
                                                  std::max(1u, pipeline->localSizeY),
                                                  std::max(1u, pipeline->localSizeZ));
    m_RenderEncoder->drawMeshThreadgroups(args->buffer, argsOffsetBytes, objectThreads, meshThreads);
}

void MetalCommandList::DrawIndirect(BufferHandle commandBuffer, uint32_t drawCount, uint32_t stride)
{
    if (m_RenderEncoder == nullptr)
    {
        return;
    }
    m_Timestamps.MarkWork();
    MetalBuffer* buf = m_Device.GetMetalBuffer(commandBuffer);
    if (buf == nullptr || buf->buffer == nullptr)
    {
        return;
    }
    for (uint32_t i = 0; i < drawCount; ++i)
    {
        m_RenderEncoder->drawPrimitives(m_PrimitiveType, buf->buffer, static_cast<NS::UInteger>(i) * stride);
    }
}

void MetalCommandList::DrawIndexedIndirect(BufferHandle commandBuffer, uint32_t drawCount, uint32_t stride)
{
    RecordIndexedIndirect(commandBuffer, drawCount, stride, 0);
}

void MetalCommandList::DrawIndexedIndirectWithConstantCount(BufferHandle commandBuffer, BufferHandle countBuffer,
                                                           uint32_t drawCount, uint32_t stride,
                                                           size_t commandBufferOffset)
{
    if (m_Device.GetCapabilities().supportsDrawIndirectCountNative)
    {
        DrawIndexedIndirectCount(commandBuffer, countBuffer, drawCount, stride, commandBufferOffset);
        return;
    }
    RecordIndexedIndirect(commandBuffer, drawCount, stride, commandBufferOffset);
}

void MetalCommandList::RecordIndexedIndirect(BufferHandle commandBuffer, uint32_t drawCount, uint32_t stride,
                                             size_t commandBufferOffset)
{
    if (m_RenderEncoder == nullptr)
    {
        return;
    }
    m_Timestamps.MarkWork();
    MetalBuffer* cmdBuf = m_Device.GetMetalBuffer(commandBuffer);
    if (cmdBuf == nullptr || cmdBuf->buffer == nullptr || m_IndexMtlBuffer == nullptr)
    {
        return;
    }
    for (uint32_t i = 0; i < drawCount; ++i)
    {
        m_RenderEncoder->drawIndexedPrimitives(m_PrimitiveType, m_IndexType, m_IndexMtlBuffer, 0, cmdBuf->buffer,
                                               commandBufferOffset + static_cast<size_t>(i) * stride);
    }
}

void MetalCommandList::DrawIndexedIndirectCount(BufferHandle commandBuffer, BufferHandle countBuffer,
                                                uint32_t maxDrawCount, uint32_t stride, size_t commandBufferOffset,
                                                size_t countBufferOffset)
{
    if (m_RenderEncoder == nullptr)
    {
        return;
    }
#ifndef NDEBUG
    if (!m_PassMayDrawIndirectCount)
    {
        Logger::Log::Error(
            "MetalCommandList::DrawIndexedIndirectCount: render pass begun with mayDrawIndirectCount == false "
            "(declare RGBufferRead::Indirect in the render graph)");
        assert(false && "DrawIndexedIndirectCount called in a render pass with mayDrawIndirectCount == false "
                        "(missing RGBufferRead::Indirect read)");
    }
#endif
    m_Timestamps.MarkWork();
    if (maxDrawCount == 0)
    {
        return;
    }
    const MetalBuffer* records = m_Device.GetMetalBuffer(commandBuffer);
    const MetalBuffer* count = m_Device.GetMetalBuffer(countBuffer);
    if (const char* error = FindIndirectCountDrawError(records, count, m_IndexMtlBuffer, maxDrawCount, stride,
                                                        commandBufferOffset, countBufferOffset))
    {
        Logger::Log::Error("MetalCommandList::DrawIndexedIndirectCount: {}; the draw is skipped", error);
        return;
    }
    // The commands reach the index buffer through its GPU address, which
    // Metal does not see; declare it like an argument-buffer resource.
    if (m_EncoderResidents.try_emplace(m_IndexMtlBuffer, MTL::ResourceUsageRead).second)
    {
        m_RenderEncoder->useResource(m_IndexMtlBuffer, MTL::ResourceUsageRead, MTL::RenderStageVertex);
    }
    const bool texturedForward = m_FragmentSamplesTextures &&
                                 m_CurrentDebugEventName.starts_with("RenderEntities[");
    MetalIndirectCountEncoder::Draw draw{};
    draw.UseDirectDraws = m_UsesPaddedCountedDraws;
    draw.Records = records;
    draw.RecordsOffset = commandBufferOffset;
    draw.RecordStride = stride;
    draw.Count = count;
    draw.CountOffset = countBufferOffset;
    draw.MaxDrawCount = maxDrawCount;
    draw.Indices = m_IndexMtlBuffer;
    draw.IndexType = m_IndexType;
    draw.PrimitiveType = m_PrimitiveType;
    const bool encoded = m_IndirectCount.EncodeDraw(m_RenderEncoder, draw);
    static const bool s_LogTexturedCountedForward = Platform::EnvironmentSwitchEnabled(
        "GE_METAL_LOG_TEXTURED_COUNTED_FORWARD", false);
    if (s_LogTexturedCountedForward && encoded && texturedForward)
    {
        static std::atomic_flag s_PaddedLogged;
        static std::atomic_flag s_CommandBufferLogged;
        auto& logged = draw.UseDirectDraws ? s_PaddedLogged : s_CommandBufferLogged;
        if (!logged.test_and_set(std::memory_order_relaxed))
        {
            Logger::Log::Info("Metal textured forward counted draw encoded via {}",
                              draw.UseDirectDraws ? "padded draws" : "indirect command buffer");
        }
    }
}

void MetalCommandList::Dispatch(uint32_t x, uint32_t y, uint32_t z)
{
    MTL::ComputeCommandEncoder* enc = EnsureComputeEncoder();
    if (enc == nullptr)
    {
        return;
    }
    const MetalPipeline* pipeline = m_Device.GetMetalPipeline(m_CurrentPipelineHandle);
    if (pipeline == nullptr || pipeline->computePipeline == nullptr)
    {
        Logger::Log::Error("MetalCommandList::Dispatch: no compute pipeline bound");
        return;
    }
    m_ComputeEncoderTouchesDeviceAddresses |= pipeline->usesDeviceAddresses;
    enc->setComputePipelineState(pipeline->computePipeline);
    ApplyPushConstants();
    // Engine Dispatch() takes threadgroup counts (like vkCmdDispatch); the
    // per-group size is the shader's SPIR-V workgroup size, captured at
    // translation time. Hand-written MSL kernels fall back to a 1D group
    // sized by the PSO's execution width.
    enc->dispatchThreadgroups(MTL::Size(x, y, z), ComputeThreadsPerThreadgroup(*pipeline));
}

void MetalCommandList::DispatchIndirect(BufferHandle argsBuffer, size_t argsOffsetBytes)
{
    MTL::ComputeCommandEncoder* enc = EnsureComputeEncoder();
    if (enc == nullptr)
    {
        return;
    }
    const MetalPipeline* pipeline = m_Device.GetMetalPipeline(m_CurrentPipelineHandle);
    if (pipeline == nullptr || pipeline->computePipeline == nullptr)
    {
        Logger::Log::Error("MetalCommandList::DispatchIndirect: no compute pipeline bound");
        return;
    }
    MetalBuffer* args = m_Device.GetMetalBuffer(argsBuffer);
    if (args == nullptr || args->buffer == nullptr)
    {
        return;
    }
    m_ComputeEncoderTouchesDeviceAddresses |= pipeline->usesDeviceAddresses;
    enc->setComputePipelineState(pipeline->computePipeline);
    ApplyPushConstants();
    // The indirect buffer supplies groupCountX/Y/Z (VkDispatchIndirectCommand
    // layout); threadsPerThreadgroup is still the PSO's local size — same
    // resolution as Dispatch(), with the execution-width fallback for
    // hand-written MSL kernels that don't carry a SPIR-V workgroup size.
    enc->dispatchThreadgroups(args->buffer, static_cast<NS::UInteger>(argsOffsetBytes),
                              ComputeThreadsPerThreadgroup(*pipeline));
}

// ---------------------------------------------------------------------------
// Copies / clears
// ---------------------------------------------------------------------------

void MetalCommandList::CopyBuffer(BufferHandle src, BufferHandle dst, size_t size, size_t srcOffset, size_t dstOffset)
{
    MTL::BlitCommandEncoder* enc = EnsureBlitEncoder();
    MetalBuffer* srcBuf = m_Device.GetMetalBuffer(src);
    MetalBuffer* dstBuf = m_Device.GetMetalBuffer(dst);
    if (enc == nullptr || srcBuf == nullptr || dstBuf == nullptr)
    {
        return;
    }
    InvalidateIndirectCountTranslationIfWritten(dstBuf);
    enc->copyFromBuffer(srcBuf->buffer, srcOffset, dstBuf->buffer, dstOffset, size);
}

void MetalCommandList::CopyTexture(TextureHandle src, TextureHandle dst)
{
    MTL::BlitCommandEncoder* enc = EnsureBlitEncoder();
    MetalTexture* srcTex = m_Device.GetMetalTexture(src);
    MetalTexture* dstTex = m_Device.GetMetalTexture(dst);
    if (enc == nullptr || srcTex == nullptr || dstTex == nullptr ||
        srcTex->texture == nullptr || dstTex->texture == nullptr)
    {
        return;
    }
    enc->copyFromTexture(srcTex->texture, dstTex->texture);
}

void MetalCommandList::CopyTextureLayer(TextureHandle src, uint32_t srcLayer, TextureHandle dst, uint32_t dstLayer)
{
    MTL::BlitCommandEncoder* enc = EnsureBlitEncoder();
    MetalTexture* srcTex = m_Device.GetMetalTexture(src);
    MetalTexture* dstTex = m_Device.GetMetalTexture(dst);
    if (enc == nullptr || srcTex == nullptr || dstTex == nullptr ||
        srcTex->texture == nullptr || dstTex->texture == nullptr)
    {
        return;
    }
    enc->copyFromTexture(srcTex->texture, srcLayer, 0, dstTex->texture, dstLayer, 0, 1, 1);
}

bool MetalCommandList::CopyTextureRegions(TextureHandle src, TextureHandle dst,
                                            std::span<const TextureRegionCopy> regions)
{
    if (regions.empty())
        return false;
    MTL::BlitCommandEncoder* enc = EnsureBlitEncoder();
    MetalTexture* srcTex = m_Device.GetMetalTexture(src);
    MetalTexture* dstTex = m_Device.GetMetalTexture(dst);
    if (enc == nullptr || srcTex == nullptr || dstTex == nullptr || srcTex->texture == nullptr ||
        dstTex->texture == nullptr)
        return false;
    for (const TextureRegionCopy& region : regions)
    {
        if (region.Width == 0 || region.Height == 0)
            continue;
        enc->copyFromTexture(srcTex->texture, region.SrcLayer, 0, MTL::Origin(region.SrcX, region.SrcY, 0),
                             MTL::Size(region.Width, region.Height, 1), dstTex->texture, region.DstLayer, 0,
                             MTL::Origin(region.DstX, region.DstY, 0));
    }
    return true;
}

void MetalCommandList::FillBuffer(BufferHandle dst, size_t offset, size_t size, uint32_t value)
{
    MetalBuffer* dstBuf = m_Device.GetMetalBuffer(dst);
    if (dstBuf == nullptr || dstBuf->buffer == nullptr || size == 0)
    {
        return;
    }
    // The engine contract fills u32s; a tiny compute kernel writes the words on
    // the compute encoder, the encoder the frame's compute work shares. A blit
    // encoder here would switch encoder type mid-frame for every fill.
    MTL::ComputePipelineState* fill = m_Device.GetFillBufferPipeline();
    MTL::ComputeCommandEncoder* enc = EnsureComputeEncoder();
    if (fill == nullptr || enc == nullptr)
    {
        return;
    }
    InvalidateIndirectCountTranslationIfWritten(dstBuf);
    struct
    {
        uint32_t value;
        uint32_t count;
    } params{value, static_cast<uint32_t>(size / 4)};
    if ((dstBuf->usage & BufferUsage::ShaderDeviceAddress) != BufferUsage::None)
    {
        m_ComputeEncoderTouchesDeviceAddresses = true;
    }
    enc->setComputePipelineState(fill);
    enc->setBuffer(dstBuf->buffer, offset, 0);
    enc->setBytes(&params, sizeof(params), 1);
    const NS::UInteger groupSize = 64;
    const NS::UInteger groups = (params.count + groupSize - 1) / groupSize;
    enc->dispatchThreadgroups(MTL::Size(groups, 1, 1), MTL::Size(groupSize, 1, 1));
    // The fill bound the destination buffer at slot 0 and its parameters at
    // slot 1 outside the descriptor-set path. Teach the per-encoder tracker
    // what those slots now hold so the next bound table re-binds when it must;
    // the encoder stays open for the following compute work.
    m_EncoderBoundSets[0] = {dstBuf->buffer, offset};
    m_EncoderBoundSets[1] = {};
}

void MetalCommandList::CopyTextureToBuffer(TextureHandle srcTexture, BufferHandle dstBuffer, uint32_t width,
                                           uint32_t height, uint32_t SrcX, uint32_t SrcY, size_t DstOffsetBytes,
                                           size_t dstRowPitchBytes)
{
    CopyTextureSubresourceToBuffer(srcTexture, 0, 0, dstBuffer, width, height, SrcX, SrcY, DstOffsetBytes,
                                   dstRowPitchBytes);
}

void MetalCommandList::CopyTextureSubresourceToBuffer(TextureHandle srcTexture, uint32_t mip, uint32_t layer,
                                                      BufferHandle dstBuffer, uint32_t width, uint32_t height,
                                                      uint32_t SrcX, uint32_t SrcY, size_t DstOffsetBytes,
                                                      size_t dstRowPitchBytes, uint32_t depth,
                                                      size_t dstSlicePitchBytes)
{
    MTL::BlitCommandEncoder* enc = EnsureBlitEncoder();
    MetalTexture* tex = m_Device.GetMetalTexture(srcTexture);
    MetalBuffer* buf = m_Device.GetMetalBuffer(dstBuffer);
    if (enc == nullptr || tex == nullptr || tex->texture == nullptr || buf == nullptr || buf->buffer == nullptr)
    {
        return;
    }
    InvalidateIndirectCountTranslationIfWritten(buf);
    const TightCopyRows tight = ComputeTightCopyRows(tex->format, width, height);
    const size_t rowPitch = dstRowPitchBytes != 0 ? dstRowPitchBytes : tight.RowBytes;
    const size_t slicePitch = dstSlicePitchBytes != 0 ? dstSlicePitchBytes : rowPitch * tight.RowCount;
    enc->copyFromTexture(tex->texture, layer, mip, MTL::Origin(SrcX, SrcY, 0), MTL::Size(width, height, depth),
                         buf->buffer, DstOffsetBytes, rowPitch, depth > 1 ? slicePitch : 0);

    // GE_METAL_DEPTH_PROBE=1: log the exact float at the readback's center
    // pixel once the GPU finishes — readback buffers are shared storage, so
    // this gives ulp-accurate depth values without a GPU capture.
    static const bool kDepthProbe = Platform::EnvironmentSwitchEnabled("GE_METAL_DEPTH_PROBE", false);
    if (kDepthProbe && tex->format == TextureFormat::D32_FLOAT && m_CommandBuffer != nullptr)
    {
        MTL::Buffer* dstBuffer = buf->buffer;
        const size_t centerOffset = DstOffsetBytes + (height / 2) * rowPitch + (width / 2) * 4;
        const uint32_t w = width;
        const uint32_t h = height;
        AddCompletedHandler(m_CommandBuffer, [dstBuffer, centerOffset, w, h](MTL::CommandBuffer*) {
            float value = 0.0f;
            std::memcpy(&value, static_cast<const uint8_t*>(dstBuffer->contents()) + centerOffset, sizeof(value));
            Logger::Log::Warning("MetalDepthProbe: {}x{} center depth = {:.9f}", w, h, value);
        });
    }
}

void MetalCommandList::ClearColorImageSubresource(TextureHandle texture, uint32_t mip, uint32_t layer,
                                                  const ColorLinear& color)
{
    if (m_CommandBuffer == nullptr || !m_IsRecording)
    {
        return;
    }
    const NS::SharedPtr<NS::AutoreleasePool> autoreleasePool = MakeCallAutoreleasePool();
    MetalTexture* tex = m_Device.GetMetalTexture(texture);
    if (tex == nullptr || tex->texture == nullptr)
    {
        return;
    }
    // The contract is a transfer clear (vkCmdClearColorImage on Vulkan), which needs only TransferDst usage. A
    // render-pass clear needs MTLTextureUsageRenderTarget; a texture without it is cleared by a blit.
    if ((tex->texture->usage() & MTL::TextureUsageRenderTarget) == 0)
    {
        ClearColorImageSubresourceByBlit(*tex, mip, layer, color);
        return;
    }
    EndActiveEncoders();
    MTL::RenderPassDescriptor* rpd = MTL::RenderPassDescriptor::alloc()->init();
    MTL::RenderPassColorAttachmentDescriptor* att = rpd->colorAttachments()->object(0);
    att->setTexture(tex->texture);
    att->setLevel(mip);
    att->setSlice(layer);
    att->setLoadAction(MTL::LoadActionClear);
    att->setStoreAction(MTL::StoreActionStore);
    att->setClearColor(MetalMappings::ToMTLClearColor(color));
    MTL::RenderCommandEncoder* enc = m_CommandBuffer->renderCommandEncoder(rpd);
    rpd->release();
    if (enc != nullptr)
    {
        enc->endEncoding();
    }
}

void MetalCommandList::ClearColorImageSubresourceByBlit(const MetalTexture& tex, uint32_t mip, uint32_t layer,
                                                        const ColorLinear& color)
{
    ClearTexel texel{};
    const uint32_t texelBytes = EncodeClearTexel(tex.format, color, texel);
    if (texelBytes == 0)
    {
        Logger::Log::Error("MetalCommandList::ClearColorImageSubresource: '{}' has no render-target usage and its "
                           "format cannot be cleared by a copy",
                           tex.debugName);
        return;
    }
    if (mip >= tex.mipLevels)
    {
        return;
    }
    const uint32_t width = std::max(1u, tex.width >> mip);
    const uint32_t height = std::max(1u, tex.height >> mip);
    // A volume's subresource is the whole mip (vkCmdClearColorImage clears
    // every depth slice of a 3D image's layer 0).
    const bool isVolume = tex.depth > 1;
    const uint32_t depth = isVolume ? std::max(1u, tex.depth >> mip) : 1u;
    const uint32_t slice = isVolume ? 0u : layer;

    // One band of rows, copied as many times as the subresource needs: a large
    // target costs a bounded staging buffer rather than one the size of the mip.
    constexpr size_t kMaxStagingBytes = size_t{1} << 20;
    const size_t rowBytes = static_cast<size_t>(width) * texelBytes;
    const uint32_t bandRows =
        static_cast<uint32_t>(std::clamp<size_t>(kMaxStagingBytes / rowBytes, 1, height));
    const size_t stagingBytes = rowBytes * bandRows;
    MTL::Buffer* staging = m_Device.GetMTLDevice()->newBuffer(stagingBytes, MTL::ResourceStorageModeShared);
    if (staging == nullptr)
    {
        Logger::Log::Error("MetalCommandList::ClearColorImageSubresource: staging allocation failed for '{}'",
                           tex.debugName);
        return;
    }
    auto* bytes = static_cast<uint8_t*>(staging->contents());
    for (size_t offset = 0; offset < stagingBytes; offset += texelBytes)
    {
        std::memcpy(bytes + offset, texel.data(), texelBytes);
    }

    MTL::BlitCommandEncoder* enc = EnsureBlitEncoder();
    if (enc == nullptr)
    {
        staging->release();
        return;
    }
    for (uint32_t z = 0; z < depth; ++z)
    {
        for (uint32_t y = 0; y < height; y += bandRows)
        {
            const uint32_t rows = std::min(bandRows, height - y);
            enc->copyFromBuffer(staging, 0, rowBytes, 0, MTL::Size(width, rows, 1), tex.texture, slice, mip,
                                MTL::Origin(0, y, z));
        }
    }
    // The command buffer retains the copy source, including before commit.
    staging->release();
}

void MetalCommandList::CopyBufferToTextureSubresource(BufferHandle srcBuffer, TextureHandle dstTexture, uint32_t mip,
                                                      uint32_t layer, uint32_t width, uint32_t height,
                                                      size_t srcOffsetBytes, size_t srcRowPitchBytes, uint32_t depth,
                                                      size_t srcSlicePitchBytes, uint32_t dstX, uint32_t dstY,
                                                      ResourceState currentState)
{
    // Metal tracks resource hazards implicitly within a command buffer, so the
    // caller-supplied layout is not needed to preserve contents on a partial copy.
    (void)currentState;
    MTL::BlitCommandEncoder* enc = EnsureBlitEncoder();
    MetalBuffer* buf = m_Device.GetMetalBuffer(srcBuffer);
    MetalTexture* tex = m_Device.GetMetalTexture(dstTexture);
    if (enc == nullptr || buf == nullptr || buf->buffer == nullptr || tex == nullptr || tex->texture == nullptr)
    {
        return;
    }
    const TightCopyRows tight = ComputeTightCopyRows(tex->format, width, height);
    const size_t rowPitch = srcRowPitchBytes != 0 ? srcRowPitchBytes : tight.RowBytes;
    const size_t slicePitch = srcSlicePitchBytes != 0 ? srcSlicePitchBytes : rowPitch * tight.RowCount;
    enc->copyFromBuffer(buf->buffer, srcOffsetBytes, rowPitch, depth > 1 ? slicePitch : 0,
                        MTL::Size(width, height, depth), tex->texture, layer, mip,
                        MTL::Origin(dstX, dstY, 0));
}

void MetalCommandList::BlitImageMip(TextureHandle texture, uint32_t srcMip, uint32_t dstMip, uint32_t layer)
{
    const NS::SharedPtr<NS::AutoreleasePool> autoreleasePool = MakeCallAutoreleasePool();
    MetalTexture* tex = m_Device.GetMetalTexture(texture);
    if (m_CommandBuffer == nullptr || !m_IsRecording || tex == nullptr || tex->texture == nullptr)
    {
        return;
    }
    const uint32_t srcW = std::max(1u, tex->width >> srcMip);
    const uint32_t srcH = std::max(1u, tex->height >> srcMip);
    const uint32_t dstW = std::max(1u, tex->width >> dstMip);
    const uint32_t dstH = std::max(1u, tex->height >> dstMip);
    if (srcW == dstW && srcH == dstH)
    {
        MTL::BlitCommandEncoder* enc = EnsureBlitEncoder();
        if (enc != nullptr)
        {
            enc->copyFromTexture(tex->texture, layer, srcMip, MTL::Origin(0, 0, 0), MTL::Size(srcW, srcH, 1),
                                 tex->texture, layer, dstMip, MTL::Origin(0, 0, 0));
        }
        return;
    }

    // Scaled blit: MTLBlitCommandEncoder copies cannot scale (vkCmdBlitImage
    // can), so sample the source mip view and draw into the destination mip
    // view with an internal fullscreen-triangle pipeline.
    if ((tex->texture->usage() & MTL::TextureUsageRenderTarget) == 0)
    {
        Logger::Log::Error("MetalCommandList::BlitImageMip: scaled blit needs RenderTarget usage on '{}'",
                           tex->debugName);
        return;
    }
    MTL::RenderPipelineState* pipeline = m_Device.GetMipBlitPipeline(tex->texture->pixelFormat());
    MTL::SamplerState* sampler = m_Device.GetMipBlitSampler();
    if (pipeline == nullptr || sampler == nullptr)
    {
        return;
    }

    EndActiveEncoders();
    MTL::Texture* srcView = tex->texture->newTextureView(tex->texture->pixelFormat(), MTL::TextureType2D,
                                                         NS::Range::Make(srcMip, 1), NS::Range::Make(layer, 1));
    MTL::Texture* dstView = tex->texture->newTextureView(tex->texture->pixelFormat(), MTL::TextureType2D,
                                                         NS::Range::Make(dstMip, 1), NS::Range::Make(layer, 1));
    if (srcView == nullptr || dstView == nullptr)
    {
        if (srcView != nullptr)
        {
            srcView->release();
        }
        if (dstView != nullptr)
        {
            dstView->release();
        }
        return;
    }
    MTL::RenderPassDescriptor* rpd = MTL::RenderPassDescriptor::alloc()->init();
    auto* attachment = rpd->colorAttachments()->object(0);
    attachment->setTexture(dstView);
    attachment->setLoadAction(MTL::LoadActionDontCare);
    attachment->setStoreAction(MTL::StoreActionStore);
    MTL::RenderCommandEncoder* blitEncoder = m_CommandBuffer->renderCommandEncoder(rpd); // autoreleased
    rpd->release();
    if (blitEncoder != nullptr)
    {
        static NS::String* const kMipBlitLabel =
            NS::String::string("GE MipBlit", NS::UTF8StringEncoding)->retain();
        blitEncoder->setLabel(kMipBlitLabel);
        blitEncoder->setRenderPipelineState(pipeline);
        blitEncoder->setFragmentTexture(srcView, 0);
        blitEncoder->setFragmentSamplerState(sampler, 0);
        blitEncoder->drawPrimitives(MTL::PrimitiveTypeTriangle, static_cast<NS::UInteger>(0),
                                    static_cast<NS::UInteger>(3));
        blitEncoder->endEncoding();
    }
    // The command buffer retains the views until execution completes.
    srcView->release();
    dstView->release();
}

// ---------------------------------------------------------------------------
// Dynamic state
// ---------------------------------------------------------------------------

void MetalCommandList::SetViewport(float x, float y, float width, float height)
{
    if (m_RenderEncoder == nullptr)
    {
        return;
    }
    // Callers pass Vulkan-style positive-height rects; the engine's Y-up
    // convention is achieved in Vulkan with a negative viewport, which is
    // Metal's native NDC orientation — no flip here.
    MTL::Viewport viewport{};
    viewport.originX = static_cast<double>(x);
    viewport.originY = static_cast<double>(y);
    viewport.width = static_cast<double>(width);
    viewport.height = static_cast<double>(height);
    viewport.znear = 0.0;
    viewport.zfar = 1.0;
    m_RenderEncoder->setViewport(viewport);
}

void MetalCommandList::SetScissor(uint32_t x, uint32_t y, uint32_t width, uint32_t height)
{
    if (m_RenderEncoder == nullptr)
    {
        return;
    }
    // Metal validation requires the scissor rect to stay inside the render
    // target; clamp defensively.
    MTL::ScissorRect rect{};
    rect.x = std::min(x, m_PassTargets.Width);
    rect.y = std::min(y, m_PassTargets.Height);
    rect.width = std::min<NS::UInteger>(width, m_PassTargets.Width - rect.x);
    rect.height = std::min<NS::UInteger>(height, m_PassTargets.Height - rect.y);
    m_RenderEncoder->setScissorRect(rect);
}

void MetalCommandList::SetDepthBounds(float /*minDepth*/, float /*maxDepth*/)
{
    // Metal has no depth-bounds test; the engine gates usage on capabilities.
}

void MetalCommandList::SetCullMode(CullModeFlags cullMode)
{
    m_DynamicRaster.CullMode = MetalMappings::ToMTLCullMode(cullMode);
    m_DynamicRaster.Overridden = true;
    if (m_RenderEncoder != nullptr)
        m_RenderEncoder->setCullMode(m_DynamicRaster.CullMode);
    else
        m_DynamicRaster.NeedsApply = true;
}

void MetalCommandList::SetFrontFace(FrontFace frontFace)
{
    m_DynamicRaster.Winding = MetalMappings::ToMTLWinding(frontFace);
    m_DynamicRaster.Overridden = true;
    if (m_RenderEncoder != nullptr)
        m_RenderEncoder->setFrontFacingWinding(m_DynamicRaster.Winding);
    else
        m_DynamicRaster.NeedsApply = true;
}

void MetalCommandList::SetDepthBiasEnable(bool enable)
{
    m_DynamicRaster.DepthBiasEnable = enable;
    m_DynamicRaster.Overridden = true;
    if (m_RenderEncoder != nullptr)
    {
        if (enable)
        {
            m_RenderEncoder->setDepthBias(m_DynamicRaster.DepthBiasConstant, m_DynamicRaster.DepthBiasSlope,
                                          m_DynamicRaster.DepthBiasClamp);
        }
        else
        {
            m_RenderEncoder->setDepthBias(0.0f, 0.0f, 0.0f);
        }
    }
    else
    {
        m_DynamicRaster.NeedsApply = true;
    }
}

void MetalCommandList::SetDepthBias(float constantFactor, float clamp, float slopeFactor)
{
    m_DynamicRaster.DepthBiasConstant = constantFactor;
    m_DynamicRaster.DepthBiasClamp = clamp;
    m_DynamicRaster.DepthBiasSlope = slopeFactor;
    m_DynamicRaster.Overridden = true;
    if (m_RenderEncoder != nullptr && m_DynamicRaster.DepthBiasEnable)
        m_RenderEncoder->setDepthBias(constantFactor, slopeFactor, clamp);
    else if (m_RenderEncoder == nullptr)
        m_DynamicRaster.NeedsApply = true;
}

void MetalCommandList::SetDepthClampEnable(bool enable)
{
    m_DynamicRaster.DepthClipMode = enable ? MTL::DepthClipModeClamp : MTL::DepthClipModeClip;
    m_DynamicRaster.Overridden = true;
    if (m_RenderEncoder != nullptr)
        m_RenderEncoder->setDepthClipMode(m_DynamicRaster.DepthClipMode);
    else
        m_DynamicRaster.NeedsApply = true;
}

void MetalCommandList::SetDepthTestEnable(bool enable)
{
    m_DynamicRaster.DepthTestEnable = enable;
    m_DynamicRaster.Overridden = true;
    if (m_RenderEncoder != nullptr)
    {
        if (const MetalPipeline* pipeline = m_Device.GetMetalPipeline(m_CurrentPipelineHandle))
        {
            if (MTL::DepthStencilState* dss =
                    SelectDynamicDepthStencilState(m_Device, m_DynamicRaster, *pipeline, m_PassTargets))
                m_RenderEncoder->setDepthStencilState(dss);
        }
    }
    else
    {
        m_DynamicRaster.NeedsApply = true;
    }
}

void MetalCommandList::SetDepthWriteEnable(bool enable)
{
    m_DynamicRaster.DepthWriteEnable = enable;
    m_DynamicRaster.Overridden = true;
    if (m_RenderEncoder != nullptr)
    {
        if (const MetalPipeline* pipeline = m_Device.GetMetalPipeline(m_CurrentPipelineHandle))
        {
            if (MTL::DepthStencilState* dss =
                    SelectDynamicDepthStencilState(m_Device, m_DynamicRaster, *pipeline, m_PassTargets))
                m_RenderEncoder->setDepthStencilState(dss);
        }
    }
    else
    {
        m_DynamicRaster.NeedsApply = true;
    }
}

void MetalCommandList::SetDepthCompareOp(CompareOp compareOp)
{
    m_DynamicRaster.DepthCompare = MetalMappings::ToMTLCompareFunction(compareOp);
    m_DynamicRaster.Overridden = true;
    if (m_RenderEncoder != nullptr)
    {
        if (const MetalPipeline* pipeline = m_Device.GetMetalPipeline(m_CurrentPipelineHandle))
        {
            if (MTL::DepthStencilState* dss =
                    SelectDynamicDepthStencilState(m_Device, m_DynamicRaster, *pipeline, m_PassTargets))
                m_RenderEncoder->setDepthStencilState(dss);
        }
    }
    else
    {
        m_DynamicRaster.NeedsApply = true;
    }
}

void MetalCommandList::SetPrimitiveTopology(PrimitiveTopology topology)
{
    m_PrimitiveType = MetalMappings::ToMTLPrimitiveType(topology);
}

// ---------------------------------------------------------------------------
// Barriers — Metal's automatic hazard tracking covers tracked resources.
// ---------------------------------------------------------------------------

void MetalCommandList::Barrier(const ResourceBarrier& /*barrier*/)
{
}

void MetalCommandList::BarrierBatch(const std::vector<ResourceBarrier>& /*barriers*/)
{
}

// ---------------------------------------------------------------------------
// Debug
// ---------------------------------------------------------------------------

void MetalCommandList::EndComputeEncoderAtEventBoundary()
{
    // Only one encoder is open at a time, so this ends the compute encoder alone.
    if (m_ComputeEncoder != nullptr)
    {
        EndActiveEncoders();
    }
}

void MetalCommandList::BeginEvent(const char* name)
{
    if (m_CommandBuffer == nullptr || name == nullptr)
    {
        return;
    }
    EndComputeEncoderAtEventBoundary();
    m_CurrentDebugEventName = name;
    const NS::SharedPtr<NS::AutoreleasePool> autoreleasePool = MakeCallAutoreleasePool();
    NS::String* label = NS::String::string(name, NS::UTF8StringEncoding);
    if (m_RenderEncoder != nullptr)
    {
        m_RenderEncoder->pushDebugGroup(label);
    }
    else if (m_ComputeEncoder != nullptr)
    {
        m_ComputeEncoder->pushDebugGroup(label);
    }
    else if (m_BlitEncoder != nullptr)
    {
        m_BlitEncoder->pushDebugGroup(label);
    }
    else
    {
        m_CommandBuffer->pushDebugGroup(label);
    }
}

void MetalCommandList::EndEvent()
{
    EndComputeEncoderAtEventBoundary();
    if (m_RenderEncoder != nullptr)
    {
        m_RenderEncoder->popDebugGroup();
    }
    else if (m_ComputeEncoder != nullptr)
    {
        m_ComputeEncoder->popDebugGroup();
    }
    else if (m_BlitEncoder != nullptr)
    {
        m_BlitEncoder->popDebugGroup();
    }
    else if (m_CommandBuffer != nullptr)
    {
        m_CommandBuffer->popDebugGroup();
    }
    m_CurrentDebugEventName.clear();
}

void MetalCommandList::SetMarker(const char* name)
{
    if (name == nullptr)
    {
        return;
    }
    const NS::SharedPtr<NS::AutoreleasePool> autoreleasePool = MakeCallAutoreleasePool();
    NS::String* label = NS::String::string(name, NS::UTF8StringEncoding);
    if (m_RenderEncoder != nullptr)
    {
        m_RenderEncoder->insertDebugSignpost(label);
    }
    else if (m_BlitEncoder != nullptr)
    {
        m_BlitEncoder->insertDebugSignpost(label);
    }
}

void MetalCommandList::GetTextureSize(TextureHandle texture, uint32_t& outWidth, uint32_t& outHeight)
{
    outWidth = 0;
    outHeight = 0;
    MetalTexture* tex = m_Device.GetMetalTexture(texture);
    if (tex != nullptr)
    {
        outWidth = tex->width;
        outHeight = tex->height;
    }
}

} // namespace Rendering
} // namespace GameEngine
