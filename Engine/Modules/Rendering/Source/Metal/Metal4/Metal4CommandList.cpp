#include "Metal4CommandList.h"

#include "Metal4Context.h"
#include "Metal4Recording.h"
#include "Metal4Support.h"

#include "../MetalArgumentBufferLayout.h"
#include "../MetalClearTexel.h"
#include "../MetalCommand/MetalCommandEncoding.h"
#include "../MetalDevice.h"
#include "../MetalIndirectCommandArena.h"
#include "../MetalIndirectCount/MetalIndirectCountResources.h"
#include "../MetalMappings.h"
#include "../MetalRasterizationRateMap.h"

#include "Logger/Logger.h"

#include <algorithm>
#include <cstring>

namespace GameEngine::Rendering
{

namespace
{
constexpr MTL::Stages kRenderEncoderStages =
    MTL::StageVertex | MTL::StageFragment | MTL::StageTile | MTL::StageObject | MTL::StageMesh;
constexpr MTL::Stages kComputeEncoderStages = MTL::StageDispatch | MTL::StageBlit | MTL::StageAccelerationStructure;
constexpr MTL::RenderStages kTableRenderStages =
    MTL::RenderStageVertex | MTL::RenderStageFragment | MTL::RenderStageObject | MTL::RenderStageMesh;

MTL4::ArgumentTable* NewArgumentTable(MTL::Device* device, const char* label, uint32_t buffers, uint32_t textures,
                                      uint32_t samplers)
{
    const NS::SharedPtr<NS::AutoreleasePool> autoreleasePool = MakeCallAutoreleasePool();
    MTL4::ArgumentTableDescriptor* descriptor = MTL4::ArgumentTableDescriptor::alloc()->init();
    descriptor->setMaxBufferBindCount(buffers);
    descriptor->setMaxTextureBindCount(textures);
    descriptor->setMaxSamplerStateBindCount(samplers);
    descriptor->setLabel(NS::String::string(label, NS::UTF8StringEncoding));
    NS::Error* error = nullptr;
    MTL4::ArgumentTable* table = device->newArgumentTable(descriptor, &error);
    descriptor->release();
    if (table == nullptr)
    {
        Logger::Log::Error("Metal4CommandList: argument table '{}' creation failed: {}", label,
                           error != nullptr ? error->localizedDescription()->utf8String() : "unknown error");
    }
    return table;
}

MTL::PrimitiveType PrimitiveTypeOf(const MetalPipeline* pipeline)
{
    return pipeline != nullptr ? pipeline->primitiveType : MTL::PrimitiveTypeTriangle;
}

MTL::Size MeshThreadsPerThreadgroup(const MetalPipeline& pipeline)
{
    return MTL::Size::Make(std::max(1u, pipeline.localSizeX), std::max(1u, pipeline.localSizeY),
                           std::max(1u, pipeline.localSizeZ));
}

MTL::Size ObjectThreadsPerThreadgroup(const MetalPipeline& pipeline)
{
    return MTL::Size::Make(std::max(1u, pipeline.objectLocalSizeX), std::max(1u, pipeline.objectLocalSizeY),
                           std::max(1u, pipeline.objectLocalSizeZ));
}
} // namespace

Metal4CommandList::Metal4CommandList(MetalDevice& device, IDevice::QueueType queue)
    : m_Device(device), m_Context(*device.GetMetal4Context()), m_Queue(queue),
      m_UploadPool(device.GetIndirectCountResources()), m_IndirectCount(device), m_EncoderFences(m_Context)
{
    MTL::Device* mtlDevice = device.GetMTLDevice();
    m_RenderTable = NewArgumentTable(mtlDevice, "GE Render Bindings", kMaxBufferBindings, 0, 0);
    m_ComputeTable = NewArgumentTable(mtlDevice, "GE Compute Bindings", kMaxBufferBindings, 0, 0);
    m_UtilityTable = NewArgumentTable(mtlDevice, "GE Utility Bindings", 2, 1, 1);
}

Metal4CommandList::~Metal4CommandList()
{
    if (m_Recording != nullptr)
    {
        // Recorded and never submitted: nothing on the GPU reads the recording.
        EndActiveEncoders();
        if (m_CommandBuffer != nullptr)
            m_CommandBuffer->endCommandBuffer();
        m_IndirectCount.FinishCommandBuffer(m_Recording->CompletionHandlers);
        if (m_UploadArena != nullptr)
            m_UploadPool->ReleaseArena(m_UploadArena);
        m_Device.RecycleRecording(*m_Recording);
    }
    for (MTL4::ArgumentTable* table : {m_RenderTable, m_ComputeTable, m_UtilityTable})
    {
        if (table != nullptr)
            table->release();
    }
}

void Metal4CommandList::Begin()
{
    if (m_IsRecording)
        return;
    if (m_Recording != nullptr)
    {
        EndActiveEncoders();
        if (m_CommandBuffer != nullptr)
        {
            m_CommandBuffer->endCommandBuffer();
            m_CommandBuffer = nullptr;
        }
        m_IndirectCount.FinishCommandBuffer(m_Recording->CompletionHandlers);
        if (m_UploadArena != nullptr)
        {
            m_UploadPool->ReleaseArena(m_UploadArena);
            m_UploadArena = nullptr;
        }
        m_Device.RecycleRecording(*m_Recording);
        m_Recording.reset();
    }
    if (m_RenderTable == nullptr || m_ComputeTable == nullptr || m_UtilityTable == nullptr || m_UploadPool == nullptr)
    {
        Logger::Log::Error("Metal4CommandList: the argument tables or the upload pool are missing; nothing records");
        m_Device.RecordSubmissionFailure();
        return;
    }
    auto recording = std::make_unique<Metal4Recording>();
    recording->Allocator = m_Context.AcquireAllocator();
    if (recording->Allocator == nullptr)
    {
        Logger::Log::Error("Metal4CommandList: failed to obtain an MTL4CommandAllocator");
        m_Device.RecordSubmissionFailure();
        m_Device.RecycleRecording(*recording);
        return;
    }
    m_Recording = std::move(recording);
    m_EncoderFences.Begin(*m_Recording);
    StartSegment();
    m_IsRecording = true;
    m_CurrentPipelineHandle = PipelineHandle{};
    m_PrimitiveType = MTL::PrimitiveTypeTriangle;
    ResetDynamicRasterFromPipeline(m_DynamicRaster, nullptr);
    m_UsesPaddedCountedDraws = false;
    m_PassMayDrawIndirectCount = false;
    m_IndexBuffer = BufferHandle{};
    m_IndexMtlBuffer = nullptr;
    m_PushConstantBytes = 0;
    m_PushConstantsDirty = false;
    m_PendingBarriers.Clear();
    m_PendingEncoderBarriers.Clear();
    m_Timestamps.Reset();
    m_IndirectCount.BeginCommandBuffer();
}

void Metal4CommandList::End()
{
    EndActiveEncoders();
    m_Timestamps.Flush();
    m_IsRecording = false;
}

std::unique_ptr<Metal4Recording> Metal4CommandList::Detach()
{
    if (m_Recording == nullptr)
        return nullptr;
    const NS::SharedPtr<NS::AutoreleasePool> autoreleasePool = MakeCallAutoreleasePool();
    EndActiveEncoders();
    m_Timestamps.Flush();
    m_EncoderFences.EndList(m_CommandBuffer);
    EndSegment();
    m_IndirectCount.FinishCommandBuffer(m_Recording->CompletionHandlers);
    if (m_UploadArena != nullptr)
    {
        m_UploadPool->CommitResidency();
        // The pool outlives a device shutdown that races the recording's completion.
        std::shared_ptr<MetalIndirectCountResources> pool = m_UploadPool;
        MetalIndirectCommandArena* arena = m_UploadArena;
        m_Recording->CompletionHandlers.push_back([pool, arena]() { pool->ReleaseArena(arena); });
        m_UploadArena = nullptr;
    }
    m_IsRecording = false;
    return std::move(m_Recording);
}

void Metal4CommandList::StartSegment()
{
    MTL4::CommandBuffer* commandBuffer = m_Context.AcquireCommandBuffer();
    if (commandBuffer == nullptr)
    {
        Logger::Log::Error("Metal4CommandList: failed to obtain an MTL4CommandBuffer");
        m_Device.RecordSubmissionFailure();
        return;
    }
    commandBuffer->beginCommandBuffer(m_Recording->Allocator);
    m_Recording->Segments.push_back({commandBuffer, {}, {}});
    m_CommandBuffer = commandBuffer;
}

void Metal4CommandList::EndSegment()
{
    if (m_CommandBuffer == nullptr)
        return;
    EndActiveEncoders();
    m_CommandBuffer->endCommandBuffer();
    m_CommandBuffer = nullptr;
}

bool Metal4CommandList::EncodeTimelineWait(IDevice::GpuSyncToken token)
{
    if (!m_IsRecording)
        return false;
    MTL::Event* event = nullptr;
    {
        std::lock_guard lock(m_Device.m_ResourceMutex);
        const MetalSemaphore* semaphore = m_Device.m_Semaphores.Get(ToGeneric(token.sem));
        if (semaphore == nullptr || semaphore->deviceEvent == nullptr)
            return false;
        event = semaphore->deviceEvent;
        event->retain();
    }
    EndSegment();
    StartSegment();
    if (m_CommandBuffer == nullptr)
    {
        event->release();
        return false;
    }
    m_Recording->Segments.back().WaitsBefore.emplace_back(event, token.value);
    return true;
}

bool Metal4CommandList::EncodeTimelineSignal(IDevice::GpuSyncToken token)
{
    if (!m_IsRecording || m_CommandBuffer == nullptr)
        return false;
    MTL::Event* event = nullptr;
    {
        std::lock_guard lock(m_Device.m_ResourceMutex);
        MetalSemaphore* semaphore = m_Device.m_Semaphores.Get(ToGeneric(token.sem));
        if (semaphore == nullptr)
            return false;
        // Only GPU work of this device waits for this point, so it stays off the CPU-visible timeline.
        if (semaphore->deviceEvent == nullptr)
            semaphore->deviceEvent = m_Device.GetMTLDevice()->newEvent();
        if (semaphore->deviceEvent == nullptr)
            return false;
        event = semaphore->deviceEvent;
        event->retain();
    }
    m_Recording->Segments.back().SignalsAfter.emplace_back(event, token.value);
    EndSegment();
    StartSegment();
    return true;
}

void Metal4CommandList::RecordTimestampQuery(MetalQueryPool& pool, uint32_t queryIndex, TimestampPoint point)
{
    m_Timestamps.Record(pool, queryIndex, point, m_RenderEncoder != nullptr || m_ComputeEncoder != nullptr);
}

void Metal4CommandList::SetVisibilityResultMode(uint32_t mode, uint64_t offsetBytes)
{
    if (m_RenderEncoder != nullptr)
        m_RenderEncoder->setVisibilityResultMode(static_cast<MTL::VisibilityResultMode>(mode), offsetBytes);
}

// ---------------------------------------------------------------------------
// Encoders
// ---------------------------------------------------------------------------

void Metal4CommandList::LabelEncoder(MTL4::CommandEncoder* encoder) const
{
    if (!m_CurrentDebugEventName.empty())
        encoder->setLabel(NS::String::string(m_CurrentDebugEventName.c_str(), NS::UTF8StringEncoding));
}

void Metal4CommandList::BeginEncoderTimestamps(MTL4::RenderCommandEncoder* encoder)
{
    // The vertex and fragment stages of one render encoder run apart on Apple GPUs; each stage is
    // timed on its own so that the wait between them is not charged to the pass.
    MetalQueryPool* pool = m_Timestamps.GetPool();
    MTL4::CounterHeap* heap = pool != nullptr ? pool->GetCurrentCounterHeap() : nullptr;
    MetalQueryPool::EncoderSampleSlots slots;
    if (heap == nullptr || !m_Timestamps.ClaimEncoderSlots(true, slots))
        return;
    encoder->writeTimestamp(MTL4::TimestampGranularityPrecise, MTL::RenderStageVertex, heap, slots.Start);
    encoder->writeTimestamp(MTL4::TimestampGranularityPrecise, MTL::RenderStageFragment, heap,
                            slots.SecondStageBegin);
    m_OpenEncoderSlots = slots;
    m_OpenEncoderIsRender = true;
    m_OpenEncoderUsesCommandBufferTimestamps = false;
}

void Metal4CommandList::BeginEncoderTimestamps(MTL4::ComputeCommandEncoder* encoder)
{
    MetalQueryPool* pool = m_Timestamps.GetPool();
    MTL4::CounterHeap* heap = pool != nullptr ? pool->GetCurrentCounterHeap() : nullptr;
    MetalQueryPool::EncoderSampleSlots slots;
    if (heap == nullptr || !m_Timestamps.ClaimEncoderSlots(false, slots))
        return;
    encoder->writeTimestamp(MTL4::TimestampGranularityPrecise, heap, slots.Start);
    m_OpenEncoderSlots = slots;
    m_OpenEncoderIsRender = false;
    m_OpenEncoderUsesCommandBufferTimestamps = false;
}

void Metal4CommandList::EndEncoderTimestamps()
{
    const MetalQueryPool::EncoderSampleSlots slots = m_OpenEncoderSlots;
    const bool useCommandBuffer = m_OpenEncoderUsesCommandBufferTimestamps;
    m_OpenEncoderSlots = {};
    m_OpenEncoderUsesCommandBufferTimestamps = false;
    MetalQueryPool* pool = m_Timestamps.GetPool();
    MTL4::CounterHeap* heap = pool != nullptr ? pool->GetCurrentCounterHeap() : nullptr;
    if (slots.Start == UINT32_MAX || heap == nullptr)
        return;
    if (m_OpenEncoderIsRender && !useCommandBuffer && m_RenderEncoder != nullptr)
    {
        m_RenderEncoder->writeTimestamp(MTL4::TimestampGranularityPrecise, MTL::RenderStageVertex, heap,
                                        slots.FirstStageEnd);
        m_RenderEncoder->writeTimestamp(MTL4::TimestampGranularityPrecise, MTL::RenderStageFragment, heap, slots.End);
    }
    else if (!m_OpenEncoderIsRender || useCommandBuffer)
    {
        // An encoder timestamp runs in the dispatch stage and does not wait for copies of the
        // encoder, and command-buffer render fallback timestamps bracket the closed encoder.
        m_CommandBuffer->writeTimestampIntoHeap(heap, slots.End);
    }
}

void Metal4CommandList::EndActiveEncoders()
{
    if (m_RenderEncoder != nullptr)
    {
        if (m_InRenderPass)
        {
            // Vulkan allows a copy or dispatch inside a render pass; Metal does not, and the draws
            // recorded after the interruption are lost.
            static bool s_Logged = false;
            if (!s_Logged)
            {
                Logger::Log::Error("Metal4CommandList: render encoder interrupted mid-pass; later draws in this pass "
                                   "are dropped (mid-pass copy, dispatch or clear)");
                s_Logged = true;
            }
        }
        EndRenderEncoder();
        m_InRenderPass = false;
    }
    EndComputeEncoder();
}

void Metal4CommandList::EndRenderEncoder()
{
    const bool useCommandBufferTimestamps = m_OpenEncoderUsesCommandBufferTimestamps;
    if (!useCommandBufferTimestamps)
        EndEncoderTimestamps();
    m_IndirectCount.EndRenderEncoder(m_RenderEncoder);
    m_EncoderFences.EndEncoder(m_RenderEncoder, kRenderEncoderStages);
    m_RenderEncoder->endEncoding();
    m_RenderEncoder->release();
    m_RenderEncoder = nullptr;
    if (useCommandBufferTimestamps)
        EndEncoderTimestamps();
    m_Timestamps.LatchEncoderEnd();
}

void Metal4CommandList::EndComputeEncoder()
{
    if (m_ComputeEncoder == nullptr)
        return;
    m_EncoderFences.EndEncoder(m_ComputeEncoder, kComputeEncoderStages);
    m_ComputeEncoder->endEncoding();
    EndEncoderTimestamps();
    m_ComputeEncoder->release();
    m_ComputeEncoder = nullptr;
    m_PendingEncoderBarriers.Clear();
    m_Timestamps.LatchEncoderEnd();
}

MTL4::ComputeCommandEncoder* Metal4CommandList::EnsureComputeEncoder()
{
    if (m_CommandBuffer == nullptr || !m_IsRecording)
        return nullptr;
    m_Timestamps.MarkWork();
    if (m_ComputeEncoder == nullptr)
    {
        const NS::SharedPtr<NS::AutoreleasePool> autoreleasePool = MakeCallAutoreleasePool();
        EndActiveEncoders();
        // Any compute or copy may write draw records or counts.
        m_IndirectCount.InvalidateTranslation();
        m_ComputeEncoder = m_CommandBuffer->computeCommandEncoder(); // autoreleased
        if (m_ComputeEncoder == nullptr)
        {
            Logger::Log::Error("Metal4CommandList: failed to create a compute command encoder");
            return nullptr;
        }
        m_ComputeEncoder->retain();
        m_EncoderFences.BeginEncoder();
        LabelEncoder(m_ComputeEncoder);
        BeginEncoderTimestamps(m_ComputeEncoder);
        m_ComputeEncoder->setArgumentTable(m_ComputeTable);
    }
    FlushBarriers(m_ComputeEncoder, kComputeEncoderStages);
    return m_ComputeEncoder;
}

MTL4::CommandBuffer* Metal4CommandList::BeginExternalEncoding()
{
    if (m_CommandBuffer == nullptr || !m_IsRecording)
        return nullptr;
    m_Timestamps.MarkWork();
    EndActiveEncoders();
    m_PendingBarriers.Clear();
    m_PendingEncoderBarriers.Clear();
    if (MTL4::ComputeCommandEncoder* encoder = m_CommandBuffer->computeCommandEncoder())
    {
        encoder->barrierAfterQueueStages(MTL::StageAll, MTL::StageDispatch, MTL4::VisibilityOptionDevice);
        encoder->barrierAfterStages(MTL::StageDispatch, MTL::StageAll, MTL4::VisibilityOptionDevice);
        encoder->endEncoding();
    }
    return m_CommandBuffer;
}

void Metal4CommandList::EndExternalEncoding()
{
    if (m_CommandBuffer == nullptr || !m_IsRecording)
        return;
    if (MTL4::ComputeCommandEncoder* encoder = m_CommandBuffer->computeCommandEncoder())
    {
        encoder->barrierAfterQueueStages(MTL::StageAll, MTL::StageDispatch, MTL4::VisibilityOptionDevice);
        encoder->barrierAfterStages(MTL::StageDispatch, MTL::StageAll, MTL4::VisibilityOptionDevice);
        encoder->endEncoding();
    }
}

void Metal4CommandList::FlushBarriers(MTL4::CommandEncoder* encoder, MTL::Stages encoderStages)
{
    m_EncoderFences.Flush(encoder, encoderStages);
    std::array<Metal4PendingBarrierEntry, Metal4PendingBarrierBuckets::kMaxBuckets> drained{};
    if (encoder == m_ComputeEncoder && !m_PendingEncoderBarriers.Empty())
    {
        const uint32_t encoderCount =
            m_PendingEncoderBarriers.DrainForEncoder(encoderStages, drained.data(), drained.size());
        for (uint32_t i = 0; i < encoderCount; ++i)
        {
            const MTL::Stages after = drained[i].After & encoderStages;
            if (after != 0 && drained[i].Before != 0)
                encoder->barrierAfterEncoderStages(after, drained[i].Before, drained[i].Visibility);
        }
    }
    if (m_PendingBarriers.Empty())
        return;
    const uint32_t queueCount = m_PendingBarriers.DrainForEncoder(encoderStages, drained.data(), drained.size());
    for (uint32_t i = 0; i < queueCount; ++i)
    {
        const Metal4PendingBarrierEntry& entry = drained[i];
        encoder->barrierAfterQueueStages(entry.After, entry.Before, entry.Visibility);
        // Earlier commands of the same encoder are not part of the queue's earlier work.
        const MTL::Stages afterInEncoder = entry.After & encoderStages;
        if (afterInEncoder != 0 && encoder == m_ComputeEncoder)
            encoder->barrierAfterEncoderStages(afterInEncoder, entry.Before, entry.Visibility);
    }
}

MetalIndirectCommandArena::UploadRange Metal4CommandList::AllocateUpload(size_t bytes)
{
    if (m_UploadArena == nullptr)
        m_UploadArena = m_UploadPool->AcquireArena();
    if (m_UploadArena == nullptr)
        return {};
    return m_UploadArena->AllocateUpload(bytes);
}

void Metal4CommandList::KeepUntilComplete(MTL::Buffer* allocation)
{
    m_Device.AddAllocationResidency(allocation);
    MetalDevice* device = &m_Device;
    m_Recording->CompletionHandlers.push_back([device, allocation]() {
        device->RetireAllocationResidency(allocation);
        device->DeferRelease(allocation);
    });
}

// ---------------------------------------------------------------------------
// Render passes
// ---------------------------------------------------------------------------

void Metal4CommandList::BeginRenderPass(const RenderPassDesc& desc)
{
    if (m_CommandBuffer == nullptr || !m_IsRecording)
        return;
    const NS::SharedPtr<NS::AutoreleasePool> autoreleasePool = MakeCallAutoreleasePool();
    EndActiveEncoders();

    MTL4::RenderPassDescriptor* rpd = MTL4::RenderPassDescriptor::alloc()->init();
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
    // Occlusion queries of the pass write into the query pool's visibility buffer.
    if (IQueryPool* queryPool = m_Device.GetQueryPool())
    {
        if (MTL::Buffer* visibility = static_cast<MetalQueryPool*>(queryPool)->GetCurrentVisibilityBuffer())
            rpd->setVisibilityResultBuffer(visibility);
    }

    // Encoded ahead of the render encoder: the pass's counted draws execute what it encodes.
    m_PassMayDrawIndirectCount = desc.mayDrawIndirectCount;
    if (desc.mayDrawIndirectCount)
        m_IndirectCount.PrepareRenderPass(m_CommandBuffer, m_EncoderFences, m_PendingBarriers.AllAfterStages());
    m_Timestamps.MarkWork();
    bool useCommandBufferTimestamps = false;
    if (MetalQueryPool* pool = m_Timestamps.GetPool(); pool != nullptr && pool->UsesCommandBufferRenderTimestamps())
    {
        if (MTL4::CounterHeap* heap = pool->GetCurrentCounterHeap())
        {
            MetalQueryPool::EncoderSampleSlots slots;
            if (m_Timestamps.ClaimEncoderSlots(false, slots))
            {
                m_CommandBuffer->writeTimestampIntoHeap(heap, slots.Start);
                m_OpenEncoderSlots = slots;
                m_OpenEncoderIsRender = true;
                m_OpenEncoderUsesCommandBufferTimestamps = true;
                useCommandBufferTimestamps = true;
            }
        }
    }
    m_RenderEncoder = m_CommandBuffer->renderCommandEncoder(rpd); // autoreleased
    rpd->release();
    if (m_RenderEncoder == nullptr)
    {
        if (useCommandBufferTimestamps)
        {
            EndEncoderTimestamps();
            m_Timestamps.LatchEncoderEnd();
        }
        Logger::Log::Error("Metal4CommandList: failed to create a render command encoder");
        return;
    }
    m_RenderEncoder->retain();
    m_EncoderFences.BeginEncoder();
    for (uint32_t i = 0; i < desc.colorTargetCount; ++i)
        m_EncoderFences.RecordWrite(desc.colorTargets[i]);
    if (desc.depthTarget.IsValid())
        m_EncoderFences.RecordWrite(desc.depthTarget);
    LabelEncoder(m_RenderEncoder);
    m_InRenderPass = true;
    m_AppliedRenderPipeline = {};
    if (!useCommandBufferTimestamps)
        BeginEncoderTimestamps(m_RenderEncoder);
    FlushBarriers(m_RenderEncoder, kRenderEncoderStages);
    m_RenderEncoder->setArgumentTable(m_RenderTable, kTableRenderStages);
    ApplyRenderState();
}

void Metal4CommandList::EndRenderPass()
{
    if (m_RenderEncoder != nullptr)
        EndRenderEncoder();
    m_InRenderPass = false;
    m_PassMayDrawIndirectCount = false;
}

void Metal4CommandList::ApplyRenderState()
{
    if (m_RenderEncoder == nullptr || !m_CurrentPipelineHandle.IsValid())
        return;
    const bool samePipeline = (m_AppliedRenderPipeline == m_CurrentPipelineHandle);
    if (samePipeline && !m_DynamicRaster.NeedsApply)
        return;
    const MetalPipeline* pipeline = m_Device.GetMetalPipeline(m_CurrentPipelineHandle);
    // A sticky pipeline made for other attachment formats waits for the pass's own SetPipeline:
    // Metal validates the formats when the pipeline binds.
    if (pipeline == nullptr || pipeline->renderPipeline == nullptr || pipeline->formatKey != m_PassTargets.FormatKey)
        return;
    if (!samePipeline)
        m_RenderEncoder->setRenderPipelineState(pipeline->renderPipeline);
    ApplyDynamicRasterToEncoder(m_RenderEncoder, m_Device, m_DynamicRaster, *pipeline, pipeline->fillMode, m_PassTargets);
    m_DynamicRaster.NeedsApply = false;
    m_AppliedRenderPipeline = m_CurrentPipelineHandle;
}

void Metal4CommandList::FlushPushConstants()
{
    if (!m_PushConstantsDirty || m_PushConstantBytes == 0)
        return;
    const MetalIndirectCommandArena::UploadRange upload = AllocateUpload(m_PushConstantBytes);
    if (upload.Buffer == nullptr)
    {
        Logger::Log::Error("Metal4CommandList: push constant upload failed; the command reads stale constants");
        return;
    }
    std::memcpy(upload.Data, m_PushConstantData.data(), m_PushConstantBytes);
    m_RenderTable->setAddress(upload.GpuAddress, kPushConstantBufferIndex);
    m_ComputeTable->setAddress(upload.GpuAddress, kPushConstantBufferIndex);
    m_PushConstantsDirty = false;
}

bool Metal4CommandList::PrepareDraw()
{
    if (m_RenderEncoder == nullptr)
        return false;
    m_Timestamps.MarkWork();
    FlushPushConstants();
    return true;
}

// ---------------------------------------------------------------------------
// Pipeline, vertex and binding state
// ---------------------------------------------------------------------------

void Metal4CommandList::SetPipeline(PipelineHandle pipeline)
{
    m_CurrentPipelineHandle = pipeline;
    const MetalPipeline* mp = m_Device.GetMetalPipeline(pipeline);
    m_PrimitiveType = PrimitiveTypeOf(mp);
    const bool hadDynamicOverride = m_DynamicRaster.Overridden;
    ResetDynamicRasterFromPipeline(m_DynamicRaster, mp);
    if (hadDynamicOverride)
        m_DynamicRaster.NeedsApply = true;
    m_UsesPaddedCountedDraws = mp != nullptr && mp->UsesPaddedCountedDraws;
    if (mp == nullptr)
        return;
    if (mp->type == PipelineType::Compute)
    {
        MTL4::ComputeCommandEncoder* encoder = EnsureComputeEncoder();
        if (encoder != nullptr && mp->computePipeline != nullptr)
            encoder->setComputePipelineState(mp->computePipeline);
        return;
    }
    ApplyRenderState();
}

void Metal4CommandList::SetVertexBuffer(BufferHandle buffer, uint32_t slot)
{
    if (slot >= m_VertexBuffers.size())
        return;
    m_VertexBuffers[slot] = buffer;
    // The table keeps the bind across render passes, as Vulkan does.
    const MetalBuffer* metalBuffer = m_Device.GetMetalBuffer(buffer);
    if (metalBuffer != nullptr && metalBuffer->buffer != nullptr)
        m_RenderTable->setAddress(metalBuffer->buffer->gpuAddress(), MetalVertexBufferIndex(slot));
}

void Metal4CommandList::SetIndexBuffer(BufferHandle buffer, IndexType indexType)
{
    m_IndexBuffer = buffer;
    const MetalBuffer* indexBuffer = m_Device.GetMetalBuffer(buffer);
    m_IndexMtlBuffer = indexBuffer != nullptr ? indexBuffer->buffer : nullptr;
    m_IndexType = MetalMappings::ToMTLIndexType(indexType);
}

void Metal4CommandList::SetConstants(uint32_t slot, size_t size, const void* data)
{
    SetConstants(slot, 0, size, data);
}

void Metal4CommandList::SetConstants(uint32_t /*slot*/, uint32_t offset, size_t size, const void* data)
{
    if (data == nullptr || offset + size > kMaxPushConstantBytes)
    {
        Logger::Log::Error("Metal4CommandList::SetConstants: payload exceeds the 128-byte push constant policy");
        return;
    }
    std::memcpy(m_PushConstantData.data() + offset, data, size);
    m_PushConstantBytes = std::max(m_PushConstantBytes, static_cast<uint32_t>(offset + size));
    m_PushConstantsDirty = true;
}

bool Metal4CommandList::SetPushConstantsByName(const char* rangeName, const void* data, size_t size, uint32_t offset)
{
    const MetalPipeline* pipeline = m_Device.GetMetalPipeline(m_CurrentPipelineHandle);
    uint32_t rangeOffset = 0;
    if (pipeline == nullptr || rangeName == nullptr || !FindPushRangeOffset(*pipeline, rangeName, rangeOffset))
        return false;
    SetConstants(0, rangeOffset + offset, size, data);
    return true;
}

bool Metal4CommandList::SetPushConstantsById(uint32_t rangeId, const void* data, size_t size, uint32_t offset)
{
    const MetalPipeline* pipeline = m_Device.GetMetalPipeline(m_CurrentPipelineHandle);
    if (pipeline == nullptr || rangeId >= pipeline->pushRanges.size())
        return false;
    SetConstants(0, pipeline->pushRanges[rangeId].offset + offset, size, data);
    return true;
}

void Metal4CommandList::BindDescriptorSet(uint32_t set, DescriptorSetHandle descriptorSet, PipelineHandle pipeline)
{
    MetalDescriptorSet* ds = m_Device.GetMetalDescriptorSet(descriptorSet);
    if (ds == nullptr || ds->argumentBuffer == nullptr || set >= kPushConstantBufferIndex)
        return;
    // The residency list is unused here, but its rebuild also refreshes writesIndirectArguments.
    if (ds->residentsDirty)
        ds->RebuildCompactResidents();
    const MetalPipeline* mp = m_Device.GetMetalPipeline(pipeline);
    if (mp != nullptr)
    {
        ValidateSetAgainstPipeline(set, *ds, *mp);
        AssertSetDeclaresShaderWrites(set, *ds, *mp);
    }
    const bool compute = mp != nullptr ? mp->type == PipelineType::Compute : m_RenderEncoder == nullptr;
    const MTL::GPUAddress address = ds->argumentBuffer->gpuAddress() + ds->argumentOffset;
    if (compute)
    {
        m_ComputeTable->setAddress(address, set);
        return;
    }
    m_RenderTable->setAddress(address, set);
    // A pass that may write draw records or counts: later passes must not draw from a translation
    // encoded before it.
    if (ds->writesIndirectArguments)
        m_IndirectCount.InvalidateTranslation();
}

// ---------------------------------------------------------------------------
// Draws and dispatches
// ---------------------------------------------------------------------------

void Metal4CommandList::Draw(uint32_t vertexCount, uint32_t instanceCount)
{
    Draw(vertexCount, instanceCount, 0, 0);
}

void Metal4CommandList::Draw(uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex,
                             uint32_t firstInstance)
{
    if (!PrepareDraw())
        return;
    m_RenderEncoder->drawPrimitives(m_PrimitiveType, firstVertex,
                                    vertexCount, instanceCount, firstInstance);
}

void Metal4CommandList::DrawIndexed(uint32_t indexCount, uint32_t instanceCount)
{
    DrawIndexed(indexCount, instanceCount, 0, 0, 0);
}

void Metal4CommandList::DrawIndexed(uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex,
                                    int32_t vertexOffset, uint32_t firstInstance)
{
    if (!PrepareDraw())
        return;
    if (m_IndexMtlBuffer == nullptr)
    {
        Logger::Log::Error("Metal4CommandList::DrawIndexed: no index buffer bound");
        return;
    }
    const size_t indexSize = m_IndexType == MTL::IndexTypeUInt16 ? 2 : 4;
    const size_t offset = static_cast<size_t>(firstIndex) * indexSize;
    const size_t length = m_IndexMtlBuffer->length();
    if (offset >= length)
        return;
    m_RenderEncoder->drawIndexedPrimitives(m_PrimitiveType,
                                           indexCount, m_IndexType, m_IndexMtlBuffer->gpuAddress() + offset,
                                           length - offset, instanceCount, vertexOffset, firstInstance);
}

void Metal4CommandList::DrawMeshTasks(uint32_t taskCount)
{
    if (taskCount == 0 || !PrepareDraw())
        return;
    const MetalPipeline* pipeline = m_Device.GetMetalPipeline(m_CurrentPipelineHandle);
    if (pipeline == nullptr || !pipeline->isMeshPipeline)
    {
        static bool s_Logged = false;
        if (!s_Logged)
        {
            Logger::Log::Error("Metal4CommandList::DrawMeshTasks: no mesh pipeline bound");
            s_Logged = true;
        }
        return;
    }
    m_RenderEncoder->drawMeshThreadgroups(MTL::Size::Make(taskCount, 1, 1), ObjectThreadsPerThreadgroup(*pipeline),
                                          MeshThreadsPerThreadgroup(*pipeline));
}

void Metal4CommandList::DrawMeshTasksIndirect(BufferHandle argsBuffer, size_t argsOffsetBytes)
{
    if (m_RenderEncoder == nullptr || !m_Device.GetCapabilities().supportsIndirectMeshTasks)
        return;
    const MetalPipeline* pipeline = m_Device.GetMetalPipeline(m_CurrentPipelineHandle);
    const MetalBuffer* args = m_Device.GetMetalBuffer(argsBuffer);
    constexpr size_t kArgumentBytes = 3u * sizeof(uint32_t);
    if (pipeline == nullptr || !pipeline->isMeshPipeline || args == nullptr || args->buffer == nullptr ||
        (args->usage & BufferUsage::Indirect) == BufferUsage::None || argsOffsetBytes % sizeof(uint32_t) != 0u ||
        argsOffsetBytes > args->size || args->size - argsOffsetBytes < kArgumentBytes || !PrepareDraw())
        return;
    m_RenderEncoder->drawMeshThreadgroups(args->buffer->gpuAddress() + argsOffsetBytes,
                                          ObjectThreadsPerThreadgroup(*pipeline),
                                          MeshThreadsPerThreadgroup(*pipeline));
}

void Metal4CommandList::DrawIndirect(BufferHandle commandBuffer, uint32_t drawCount, uint32_t stride)
{
    const MetalBuffer* metalBuffer = m_Device.GetMetalBuffer(commandBuffer);
    if (metalBuffer == nullptr || metalBuffer->buffer == nullptr || !PrepareDraw())
        return;
    const MTL::GPUAddress base = metalBuffer->buffer->gpuAddress();
    for (uint32_t i = 0; i < drawCount; ++i)
        m_RenderEncoder->drawPrimitives(m_PrimitiveType, base + static_cast<uint64_t>(i) * stride);
}

void Metal4CommandList::DrawIndexedIndirect(BufferHandle commandBuffer, uint32_t drawCount, uint32_t stride)
{
    const MetalBuffer* cmdBuf = m_Device.GetMetalBuffer(commandBuffer);
    if (cmdBuf == nullptr || cmdBuf->buffer == nullptr || m_IndexMtlBuffer == nullptr || !PrepareDraw())
        return;
    const MTL::GPUAddress base = cmdBuf->buffer->gpuAddress();
    for (uint32_t i = 0; i < drawCount; ++i)
    {
        m_RenderEncoder->drawIndexedPrimitives(m_PrimitiveType, m_IndexType, m_IndexMtlBuffer->gpuAddress(),
                                               m_IndexMtlBuffer->length(), base + static_cast<uint64_t>(i) * stride);
    }
}

void Metal4CommandList::DrawIndexedIndirectCount(BufferHandle commandBuffer, BufferHandle countBuffer,
                                                 uint32_t maxDrawCount, uint32_t stride, size_t commandBufferOffset,
                                                 size_t countBufferOffset)
{
    if (maxDrawCount == 0 || !PrepareDraw())
        return;
#ifndef NDEBUG
    if (!m_PassMayDrawIndirectCount)
    {
        Logger::Log::Error(
            "Metal4CommandList::DrawIndexedIndirectCount: render pass begun with mayDrawIndirectCount == false "
            "(declare RGBufferRead::Indirect in the render graph)");
        assert(false && "DrawIndexedIndirectCount called in a render pass with mayDrawIndirectCount == false "
                        "(missing RGBufferRead::Indirect read)");
    }
#endif
    const MetalBuffer* records = m_Device.GetMetalBuffer(commandBuffer);
    const MetalBuffer* count = m_Device.GetMetalBuffer(countBuffer);
    if (const char* error = FindIndirectCountDrawError(records, count, m_IndexMtlBuffer, maxDrawCount, stride,
                                                        commandBufferOffset, countBufferOffset))
    {
        Logger::Log::Error("Metal4CommandList::DrawIndexedIndirectCount: {}; the draw is skipped", error);
        return;
    }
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
    m_IndirectCount.EncodeDraw(m_RenderEncoder, draw);
}

void Metal4CommandList::Dispatch(uint32_t x, uint32_t y, uint32_t z)
{
    MTL4::ComputeCommandEncoder* encoder = EnsureComputeEncoder();
    if (encoder == nullptr)
        return;
    const MetalPipeline* pipeline = m_Device.GetMetalPipeline(m_CurrentPipelineHandle);
    if (pipeline == nullptr || pipeline->computePipeline == nullptr)
    {
        Logger::Log::Error("Metal4CommandList::Dispatch: no compute pipeline bound");
        return;
    }
    encoder->setComputePipelineState(pipeline->computePipeline);
    FlushPushConstants();
    encoder->dispatchThreadgroups(MTL::Size(x, y, z), ComputeThreadsPerThreadgroup(*pipeline));
}

void Metal4CommandList::DispatchIndirect(BufferHandle argsBuffer, size_t argsOffsetBytes)
{
    MTL4::ComputeCommandEncoder* encoder = EnsureComputeEncoder();
    if (encoder == nullptr)
        return;
    const MetalPipeline* pipeline = m_Device.GetMetalPipeline(m_CurrentPipelineHandle);
    if (pipeline == nullptr || pipeline->computePipeline == nullptr)
    {
        Logger::Log::Error("Metal4CommandList::DispatchIndirect: no compute pipeline bound");
        return;
    }
    const MetalBuffer* args = m_Device.GetMetalBuffer(argsBuffer);
    if (args == nullptr || args->buffer == nullptr)
        return;
    encoder->setComputePipelineState(pipeline->computePipeline);
    FlushPushConstants();
    encoder->dispatchThreadgroups(args->buffer->gpuAddress() + argsOffsetBytes,
                                  ComputeThreadsPerThreadgroup(*pipeline));
}

// ---------------------------------------------------------------------------
// Copies and clears
// ---------------------------------------------------------------------------

void Metal4CommandList::CopyBuffer(BufferHandle src, BufferHandle dst, size_t size, size_t srcOffset,
                                   size_t dstOffset)
{
    MTL4::ComputeCommandEncoder* encoder = EnsureComputeEncoder();
    m_EncoderFences.RecordWrite(dst);
    const MetalBuffer* srcBuf = m_Device.GetMetalBuffer(src);
    const MetalBuffer* dstBuf = m_Device.GetMetalBuffer(dst);
    if (encoder == nullptr || srcBuf == nullptr || dstBuf == nullptr)
        return;
    encoder->copyFromBuffer(srcBuf->buffer, srcOffset, dstBuf->buffer, dstOffset, size);
}

void Metal4CommandList::CopyTexture(TextureHandle src, TextureHandle dst)
{
    MTL4::ComputeCommandEncoder* encoder = EnsureComputeEncoder();
    m_EncoderFences.RecordWrite(dst);
    const MetalTexture* srcTex = m_Device.GetMetalTexture(src);
    const MetalTexture* dstTex = m_Device.GetMetalTexture(dst);
    if (encoder == nullptr || srcTex == nullptr || dstTex == nullptr || srcTex->texture == nullptr ||
        dstTex->texture == nullptr)
        return;
    encoder->copyFromTexture(srcTex->texture, dstTex->texture);
}

void Metal4CommandList::CopyTextureLayer(TextureHandle src, uint32_t srcLayer, TextureHandle dst, uint32_t dstLayer)
{
    MTL4::ComputeCommandEncoder* encoder = EnsureComputeEncoder();
    m_EncoderFences.RecordWrite(dst);
    const MetalTexture* srcTex = m_Device.GetMetalTexture(src);
    const MetalTexture* dstTex = m_Device.GetMetalTexture(dst);
    if (encoder == nullptr || srcTex == nullptr || dstTex == nullptr || srcTex->texture == nullptr ||
        dstTex->texture == nullptr)
        return;
    encoder->copyFromTexture(srcTex->texture, srcLayer, 0, dstTex->texture, dstLayer, 0, 1, 1);
}

bool Metal4CommandList::CopyTextureRegions(TextureHandle src, TextureHandle dst,
                                             std::span<const TextureRegionCopy> regions)
{
    if (regions.empty())
        return false;
    MTL4::ComputeCommandEncoder* encoder = EnsureComputeEncoder();
    m_EncoderFences.RecordWrite(dst);
    const MetalTexture* srcTex = m_Device.GetMetalTexture(src);
    const MetalTexture* dstTex = m_Device.GetMetalTexture(dst);
    if (encoder == nullptr || srcTex == nullptr || dstTex == nullptr || srcTex->texture == nullptr ||
        dstTex->texture == nullptr)
        return false;
    for (const TextureRegionCopy& region : regions)
    {
        if (region.Width == 0 || region.Height == 0)
            continue;
        encoder->copyFromTexture(srcTex->texture, region.SrcLayer, 0, MTL::Origin(region.SrcX, region.SrcY, 0),
                                 MTL::Size(region.Width, region.Height, 1), dstTex->texture, region.DstLayer, 0,
                                 MTL::Origin(region.DstX, region.DstY, 0));
    }
    return true;
}

void Metal4CommandList::FillBuffer(BufferHandle dst, size_t offset, size_t size, uint32_t value)
{
    const MetalBuffer* dstBuf = m_Device.GetMetalBuffer(dst);
    if (dstBuf == nullptr || dstBuf->buffer == nullptr || size == 0)
        return;
    MTL4::ComputeCommandEncoder* encoder = EnsureComputeEncoder();
    m_EncoderFences.RecordWrite(dst);
    if (encoder == nullptr)
        return;
    // The engine fills 32-bit words, the encoder fills bytes: a word that repeats one byte uses the
    // byte fill, any other word the fill kernel.
    const uint8_t b0 = static_cast<uint8_t>(value & 0xFF);
    if (value == b0 * 0x01010101u)
    {
        encoder->fillBuffer(dstBuf->buffer, NS::Range(offset, size), b0);
        return;
    }
    MTL::ComputePipelineState* fill = m_Device.GetFillBufferPipeline();
    struct FillParams
    {
        uint32_t Value;
        uint32_t Count;
    };
    const MetalIndirectCommandArena::UploadRange params = AllocateUpload(sizeof(FillParams));
    if (fill == nullptr || params.Buffer == nullptr)
        return;
    const FillParams fillParams{value, static_cast<uint32_t>(size / 4)};
    std::memcpy(params.Data, &fillParams, sizeof(fillParams));
    m_UtilityTable->setAddress(dstBuf->buffer->gpuAddress() + offset, 0);
    m_UtilityTable->setAddress(params.GpuAddress, 1);
    encoder->setArgumentTable(m_UtilityTable);
    encoder->setComputePipelineState(fill);
    constexpr NS::UInteger kGroupSize = 64;
    encoder->dispatchThreadgroups(MTL::Size((fillParams.Count + kGroupSize - 1) / kGroupSize, 1, 1),
                                  MTL::Size(kGroupSize, 1, 1));
    // Dispatch sets the engine pipeline again; the engine bindings come back with the table.
    encoder->setArgumentTable(m_ComputeTable);
}

void Metal4CommandList::CopyTextureToBuffer(TextureHandle srcTexture, BufferHandle dstBuffer, uint32_t width,
                                            uint32_t height, uint32_t srcX, uint32_t srcY, size_t dstOffsetBytes,
                                            size_t dstRowPitchBytes)
{
    CopyTextureSubresourceToBuffer(srcTexture, 0, 0, dstBuffer, width, height, srcX, srcY, dstOffsetBytes,
                                   dstRowPitchBytes);
}

void Metal4CommandList::CopyTextureSubresourceToBuffer(TextureHandle srcTexture, uint32_t mip, uint32_t layer,
                                                       BufferHandle dstBuffer, uint32_t width, uint32_t height,
                                                       uint32_t srcX, uint32_t srcY, size_t dstOffsetBytes,
                                                       size_t dstRowPitchBytes, uint32_t depth,
                                                       size_t dstSlicePitchBytes)
{
    MTL4::ComputeCommandEncoder* encoder = EnsureComputeEncoder();
    m_EncoderFences.RecordWrite(dstBuffer);
    const MetalTexture* metalTexture = m_Device.GetMetalTexture(srcTexture);
    const MetalBuffer* metalBuffer = m_Device.GetMetalBuffer(dstBuffer);
    if (encoder == nullptr || metalTexture == nullptr || metalTexture->texture == nullptr || metalBuffer == nullptr || metalBuffer->buffer == nullptr)
        return;
    const TightCopyRows tight = ComputeTightCopyRows(metalTexture->format, width, height);
    const size_t rowPitch = dstRowPitchBytes != 0 ? dstRowPitchBytes : tight.RowBytes;
    const size_t slicePitch = dstSlicePitchBytes != 0 ? dstSlicePitchBytes : rowPitch * tight.RowCount;
    encoder->copyFromTexture(metalTexture->texture, layer, mip, MTL::Origin(srcX, srcY, 0), MTL::Size(width, height, depth),
                             metalBuffer->buffer, dstOffsetBytes, rowPitch, depth > 1 ? slicePitch : 0);
}

void Metal4CommandList::CopyBufferToTextureSubresource(BufferHandle srcBuffer, TextureHandle dstTexture, uint32_t mip,
                                                       uint32_t layer, uint32_t width, uint32_t height,
                                                       size_t srcOffsetBytes, size_t srcRowPitchBytes, uint32_t depth,
                                                       size_t srcSlicePitchBytes, uint32_t dstX, uint32_t dstY,
                                                       ResourceState /*currentState*/)
{
    MTL4::ComputeCommandEncoder* encoder = EnsureComputeEncoder();
    m_EncoderFences.RecordWrite(dstTexture);
    const MetalBuffer* metalBuffer = m_Device.GetMetalBuffer(srcBuffer);
    const MetalTexture* metalTexture = m_Device.GetMetalTexture(dstTexture);
    if (encoder == nullptr || metalBuffer == nullptr || metalBuffer->buffer == nullptr || metalTexture == nullptr || metalTexture->texture == nullptr)
        return;
    const TightCopyRows tight = ComputeTightCopyRows(metalTexture->format, width, height);
    const size_t rowPitch = srcRowPitchBytes != 0 ? srcRowPitchBytes : tight.RowBytes;
    const size_t slicePitch = srcSlicePitchBytes != 0 ? srcSlicePitchBytes : rowPitch * tight.RowCount;
    encoder->copyFromBuffer(metalBuffer->buffer, srcOffsetBytes, rowPitch, depth > 1 ? slicePitch : 0,
                            MTL::Size(width, height, depth), metalTexture->texture, layer, mip, MTL::Origin(dstX, dstY, 0));
}

void Metal4CommandList::ClearColorImageSubresource(TextureHandle texture, uint32_t mip, uint32_t layer,
                                                   const ColorLinear& color)
{
    if (m_CommandBuffer == nullptr || !m_IsRecording)
        return;
    const NS::SharedPtr<NS::AutoreleasePool> autoreleasePool = MakeCallAutoreleasePool();
    const MetalTexture* metalTexture = m_Device.GetMetalTexture(texture);
    if (metalTexture == nullptr || metalTexture->texture == nullptr)
        return;
    // A render-pass clear needs RenderTarget usage; any other texture is cleared by a copy.
    if ((metalTexture->texture->usage() & MTL::TextureUsageRenderTarget) == 0)
    {
        ClearColorImageSubresourceByCopy(*metalTexture, mip, layer, color);
        m_EncoderFences.RecordWrite(texture);
        return;
    }
    EndActiveEncoders();
    MTL4::RenderPassDescriptor* rpd = MTL4::RenderPassDescriptor::alloc()->init();
    MTL::RenderPassColorAttachmentDescriptor* att = rpd->colorAttachments()->object(0);
    att->setTexture(metalTexture->texture);
    att->setLevel(mip);
    att->setSlice(layer);
    att->setLoadAction(MTL::LoadActionClear);
    att->setStoreAction(MTL::StoreActionStore);
    att->setClearColor(MetalMappings::ToMTLClearColor(color));
    MTL4::RenderCommandEncoder* encoder = m_CommandBuffer->renderCommandEncoder(rpd); // autoreleased
    rpd->release();
    if (encoder == nullptr)
        return;
    m_EncoderFences.BeginEncoder();
    m_EncoderFences.RecordWrite(texture);
    FlushBarriers(encoder, kRenderEncoderStages);
    m_EncoderFences.EndEncoder(encoder, kRenderEncoderStages);
    encoder->endEncoding();
}

void Metal4CommandList::ClearColorImageSubresourceByCopy(const MetalTexture& metalTexture, uint32_t mip, uint32_t layer,
                                                         const ColorLinear& color)
{
    ClearTexel texel{};
    const uint32_t texelBytes = EncodeClearTexel(metalTexture.format, color, texel);
    if (texelBytes == 0)
    {
        Logger::Log::Error("Metal4CommandList::ClearColorImageSubresource: '{}' has no render-target usage and its "
                           "format cannot be cleared by a copy",
                           metalTexture.debugName);
        return;
    }
    if (mip >= metalTexture.mipLevels)
        return;
    const uint32_t width = std::max(1u, metalTexture.width >> mip);
    const uint32_t height = std::max(1u, metalTexture.height >> mip);
    // A volume's subresource is the whole mip: vkCmdClearColorImage clears every depth slice.
    const bool isVolume = metalTexture.depth > 1;
    const uint32_t depth = isVolume ? std::max(1u, metalTexture.depth >> mip) : 1u;
    const uint32_t slice = isVolume ? 0u : layer;

    // One band of rows, copied as often as the subresource needs.
    constexpr size_t kMaxStagingBytes = size_t{1} << 20;
    const size_t rowBytes = static_cast<size_t>(width) * texelBytes;
    const uint32_t bandRows = static_cast<uint32_t>(std::clamp<size_t>(kMaxStagingBytes / rowBytes, 1, height));
    const size_t stagingBytes = rowBytes * bandRows;
    MTL4::ComputeCommandEncoder* encoder = EnsureComputeEncoder();
    if (encoder == nullptr)
        return;
    MTL::Buffer* staging = m_Device.GetMTLDevice()->newBuffer(stagingBytes, MTL::ResourceStorageModeShared);
    if (staging == nullptr)
    {
        Logger::Log::Error("Metal4CommandList::ClearColorImageSubresource: staging allocation failed for '{}'",
                           metalTexture.debugName);
        return;
    }
    auto* bytes = static_cast<uint8_t*>(staging->contents());
    for (size_t offset = 0; offset < stagingBytes; offset += texelBytes)
        std::memcpy(bytes + offset, texel.data(), texelBytes);
    // A Metal 4 command buffer does not retain what it reads.
    KeepUntilComplete(staging);
    for (uint32_t z = 0; z < depth; ++z)
    {
        for (uint32_t y = 0; y < height; y += bandRows)
        {
            const uint32_t rows = std::min(bandRows, height - y);
            encoder->copyFromBuffer(staging, 0, rowBytes, 0, MTL::Size(width, rows, 1), metalTexture.texture, slice, mip,
                                    MTL::Origin(0, y, z));
        }
    }
}

void Metal4CommandList::BlitImageMip(TextureHandle texture, uint32_t srcMip, uint32_t dstMip, uint32_t layer)
{
    const NS::SharedPtr<NS::AutoreleasePool> autoreleasePool = MakeCallAutoreleasePool();
    const MetalTexture* metalTexture = m_Device.GetMetalTexture(texture);
    if (m_CommandBuffer == nullptr || !m_IsRecording || metalTexture == nullptr || metalTexture->texture == nullptr)
        return;
    const uint32_t srcW = std::max(1u, metalTexture->width >> srcMip);
    const uint32_t srcH = std::max(1u, metalTexture->height >> srcMip);
    const uint32_t dstW = std::max(1u, metalTexture->width >> dstMip);
    const uint32_t dstH = std::max(1u, metalTexture->height >> dstMip);
    if (srcW == dstW && srcH == dstH)
    {
        if (MTL4::ComputeCommandEncoder* encoder = EnsureComputeEncoder())
        {
            encoder->copyFromTexture(metalTexture->texture, layer, srcMip, MTL::Origin(0, 0, 0), MTL::Size(srcW, srcH, 1),
                                     metalTexture->texture, layer, dstMip, MTL::Origin(0, 0, 0));
            m_EncoderFences.RecordWrite(texture);
        }
        return;
    }
    // A copy cannot scale, so a fullscreen triangle samples the source mip into the destination mip.
    if ((metalTexture->texture->usage() & MTL::TextureUsageRenderTarget) == 0)
    {
        Logger::Log::Error("Metal4CommandList::BlitImageMip: a scaled blit needs RenderTarget usage on '{}'",
                           metalTexture->debugName);
        return;
    }
    MTL::RenderPipelineState* pipeline = m_Device.GetMipBlitPipeline(metalTexture->texture->pixelFormat());
    MTL::SamplerState* sampler = m_Device.GetMipBlitSampler();
    if (pipeline == nullptr || sampler == nullptr)
        return;

    EndActiveEncoders();
    MTL::Texture* srcView = metalTexture->texture->newTextureView(metalTexture->texture->pixelFormat(), MTL::TextureType2D,
                                                         NS::Range::Make(srcMip, 1), NS::Range::Make(layer, 1));
    MTL::Texture* dstView = metalTexture->texture->newTextureView(metalTexture->texture->pixelFormat(), MTL::TextureType2D,
                                                         NS::Range::Make(dstMip, 1), NS::Range::Make(layer, 1));
    // A Metal 4 command buffer does not retain the views; they live until the frame completes.
    if (srcView != nullptr)
        m_Device.DeferRelease(srcView, true);
    if (dstView != nullptr)
        m_Device.DeferRelease(dstView, true);
    if (srcView == nullptr || dstView == nullptr)
        return;
    MTL4::RenderPassDescriptor* rpd = MTL4::RenderPassDescriptor::alloc()->init();
    MTL::RenderPassColorAttachmentDescriptor* attachment = rpd->colorAttachments()->object(0);
    attachment->setTexture(dstView);
    attachment->setLoadAction(MTL::LoadActionDontCare);
    attachment->setStoreAction(MTL::StoreActionStore);
    MTL4::RenderCommandEncoder* encoder = m_CommandBuffer->renderCommandEncoder(rpd); // autoreleased
    rpd->release();
    if (encoder == nullptr)
        return;
    static NS::String* const kMipBlitLabel = NS::String::string("GE MipBlit", NS::UTF8StringEncoding)->retain();
    encoder->setLabel(kMipBlitLabel);
    m_EncoderFences.BeginEncoder();
    m_EncoderFences.RecordWrite(texture);
    FlushBarriers(encoder, kRenderEncoderStages);
    m_UtilityTable->setTexture(srcView->gpuResourceID(), 0);
    m_UtilityTable->setSamplerState(sampler->gpuResourceID(), 0);
    encoder->setArgumentTable(m_UtilityTable, MTL::RenderStageFragment);
    encoder->setRenderPipelineState(pipeline);
    encoder->drawPrimitives(MTL::PrimitiveTypeTriangle, NS::UInteger(0), NS::UInteger(3));
    m_EncoderFences.EndEncoder(encoder, kRenderEncoderStages);
    encoder->endEncoding();
}

// ---------------------------------------------------------------------------
// Dynamic state
// ---------------------------------------------------------------------------

void Metal4CommandList::SetViewport(float x, float y, float width, float height)
{
    if (m_RenderEncoder == nullptr)
        return;
    // Callers pass positive-height rects. The engine's Y-up convention, a negative viewport on
    // Vulkan, is Metal's native NDC orientation.
    MTL::Viewport viewport{};
    viewport.originX = static_cast<double>(x);
    viewport.originY = static_cast<double>(y);
    viewport.width = static_cast<double>(width);
    viewport.height = static_cast<double>(height);
    viewport.znear = 0.0;
    viewport.zfar = 1.0;
    m_RenderEncoder->setViewport(viewport);
}

void Metal4CommandList::SetScissor(uint32_t x, uint32_t y, uint32_t width, uint32_t height)
{
    if (m_RenderEncoder == nullptr)
        return;
    // Metal requires the scissor rect inside the render target.
    MTL::ScissorRect rect{};
    rect.x = std::min(x, m_PassTargets.Width);
    rect.y = std::min(y, m_PassTargets.Height);
    rect.width = std::min<NS::UInteger>(width, m_PassTargets.Width - rect.x);
    rect.height = std::min<NS::UInteger>(height, m_PassTargets.Height - rect.y);
    m_RenderEncoder->setScissorRect(rect);
}

void Metal4CommandList::SetDepthBounds(float /*minDepth*/, float /*maxDepth*/)
{
    // The engine gates the depth-bounds test on a capability that Metal does not report.
}

void Metal4CommandList::SetCullMode(CullModeFlags cullMode)
{
    m_DynamicRaster.CullMode = MetalMappings::ToMTLCullMode(cullMode);
    m_DynamicRaster.Overridden = true;
    if (m_RenderEncoder != nullptr)
        m_RenderEncoder->setCullMode(m_DynamicRaster.CullMode);
    else
        m_DynamicRaster.NeedsApply = true;
}

void Metal4CommandList::SetFrontFace(FrontFace frontFace)
{
    m_DynamicRaster.Winding = MetalMappings::ToMTLWinding(frontFace);
    m_DynamicRaster.Overridden = true;
    if (m_RenderEncoder != nullptr)
        m_RenderEncoder->setFrontFacingWinding(m_DynamicRaster.Winding);
    else
        m_DynamicRaster.NeedsApply = true;
}

void Metal4CommandList::SetDepthBiasEnable(bool enable)
{
    m_DynamicRaster.DepthBiasEnable = enable;
    m_DynamicRaster.Overridden = true;
    if (m_RenderEncoder != nullptr)
    {
        if (enable)
            m_RenderEncoder->setDepthBias(m_DynamicRaster.DepthBiasConstant, m_DynamicRaster.DepthBiasSlope,
                                          m_DynamicRaster.DepthBiasClamp);
        else
            m_RenderEncoder->setDepthBias(0.0f, 0.0f, 0.0f);
    }
    else
    {
        m_DynamicRaster.NeedsApply = true;
    }
}

void Metal4CommandList::SetDepthBias(float constantFactor, float clamp, float slopeFactor)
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

void Metal4CommandList::SetDepthClampEnable(bool enable)
{
    m_DynamicRaster.DepthClipMode = enable ? MTL::DepthClipModeClamp : MTL::DepthClipModeClip;
    m_DynamicRaster.Overridden = true;
    if (m_RenderEncoder != nullptr)
        m_RenderEncoder->setDepthClipMode(m_DynamicRaster.DepthClipMode);
    else
        m_DynamicRaster.NeedsApply = true;
}

void Metal4CommandList::SetDepthTestEnable(bool enable)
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

void Metal4CommandList::SetDepthWriteEnable(bool enable)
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

void Metal4CommandList::SetDepthCompareOp(CompareOp compareOp)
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

void Metal4CommandList::SetPrimitiveTopology(PrimitiveTopology topology)
{
    m_PrimitiveType = MetalMappings::ToMTLPrimitiveType(topology);
}

// ---------------------------------------------------------------------------
// Barriers
// ---------------------------------------------------------------------------

void Metal4CommandList::Barrier(const ResourceBarrier& barrier)
{
    const MTL::Stages source = Metal4BarrierSourceStages(barrier);
    const MTL::Stages destination = Metal4BarrierDestinationStages(barrier);
    const MTL4::VisibilityOptions visibility = Metal4BarrierVisibility(barrier);
    // A render-graph barrier covers every later consumer, including passes that reuse the same
    // sampled layout without another barrier, and Metal 4 fences do not carry
    // MTL4VisibilityOptionDevice for compute texture writes consumed through aliased views (such as
    // per-mip storage writes sampled through per-layer views). When BeginEvent / EndEvent already
    // closed the compute encoder between passes, stage a consumer queue barrier so the next matching
    // encoder flushes device visibility.
    if (barrier.type == ResourceBarrier::Texture && Metal4BarrierSourceWrites(barrier) &&
        (source & MTL::StageDispatch) != 0)
    {
        if (m_ComputeEncoder != nullptr && (destination & MTL::StageFragment) != 0)
        {
            m_ComputeEncoder->barrierAfterStages(MTL::StageDispatch, MTL::StageFragment,
                                                 MTL4::VisibilityOptionDevice);
        }
        else if (m_ComputeEncoder == nullptr)
        {
            const MTL::Stages consumerStages = destination & (MTL::StageDispatch | kRenderEncoderStages);
            if (consumerStages != 0)
                StageBarrier(MTL::StageDispatch, consumerStages, MTL4::VisibilityOptionDevice);
        }
    }
    // An open translation waited only for the writers known when it was encoded.
    if (Metal4BarrierFeedsArguments(barrier))
        m_IndirectCount.InvalidateTranslation();
    if (m_EncoderFences.Order(barrier, destination))
    {
        // A barrier orders all earlier work in its source stages, not only the named resource. In
        // the open compute encoder that costs an encoder barrier, not a queue barrier.
        if (m_ComputeEncoder != nullptr)
            m_PendingEncoderBarriers.Add(source, destination, visibility);
        return;
    }
    StageBarrier(source, destination, visibility);
}

void Metal4CommandList::StageBarrier(MTL::Stages after, MTL::Stages before, MTL4::VisibilityOptions visibility)
{
    m_PendingBarriers.Add(after, before, visibility);
}

void Metal4CommandList::BarrierBatch(const std::vector<ResourceBarrier>& barriers)
{
    for (const ResourceBarrier& barrier : barriers)
        Barrier(barrier);
}

// ---------------------------------------------------------------------------
// Debug
// ---------------------------------------------------------------------------

void Metal4CommandList::BeginEvent(const char* name)
{
    if (m_CommandBuffer == nullptr || name == nullptr)
        return;
    if (m_ComputeEncoder != nullptr)
        EndComputeEncoder();
    const NS::SharedPtr<NS::AutoreleasePool> autoreleasePool = MakeCallAutoreleasePool();
    m_CurrentDebugEventName = name;
    NS::String* label = NS::String::string(name, NS::UTF8StringEncoding);
    if (m_RenderEncoder != nullptr)
        m_RenderEncoder->pushDebugGroup(label);
    else if (m_ComputeEncoder != nullptr)
        m_ComputeEncoder->pushDebugGroup(label);
    else
        m_CommandBuffer->pushDebugGroup(label);
}

void Metal4CommandList::EndEvent()
{
    if (m_ComputeEncoder != nullptr)
        EndComputeEncoder();
    if (m_RenderEncoder != nullptr)
        m_RenderEncoder->popDebugGroup();
    else if (m_ComputeEncoder != nullptr)
        m_ComputeEncoder->popDebugGroup();
    else if (m_CommandBuffer != nullptr)
        m_CommandBuffer->popDebugGroup();
    m_CurrentDebugEventName.clear();
}

void Metal4CommandList::SetMarker(const char* name)
{
    if (name == nullptr)
        return;
    const NS::SharedPtr<NS::AutoreleasePool> autoreleasePool = MakeCallAutoreleasePool();
    NS::String* label = NS::String::string(name, NS::UTF8StringEncoding);
    if (m_RenderEncoder != nullptr)
        m_RenderEncoder->insertDebugSignpost(label);
    else if (m_ComputeEncoder != nullptr)
        m_ComputeEncoder->insertDebugSignpost(label);
}

void Metal4CommandList::ClearRenderTarget(TextureHandle target, float r, float g, float b, float a)
{
    ClearColorImageSubresource(target, 0, 0, ColorLinear{r, g, b, a});
}

void Metal4CommandList::GetTextureSize(TextureHandle texture, uint32_t& outWidth, uint32_t& outHeight)
{
    outWidth = 0;
    outHeight = 0;
    if (const MetalTexture* metalTexture = m_Device.GetMetalTexture(texture))
    {
        outWidth = metalTexture->width;
        outHeight = metalTexture->height;
    }
}

} // namespace GameEngine::Rendering
