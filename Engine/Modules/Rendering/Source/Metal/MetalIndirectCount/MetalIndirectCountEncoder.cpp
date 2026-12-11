#include "MetalIndirectCountEncoder.h"

#include "../MetalCommand/MetalCommandEncoding.h"
#include "../MetalCompletedHandler.h"
#include "../MetalDevice.h"
#include "../Metal4/Metal4EncoderFences.h"

#include "Logger/Logger.h"

#include <cstring>

namespace GameEngine
{
namespace Rendering
{

MetalIndirectCountEncoder::MetalIndirectCountEncoder(MetalDevice& device)
    : m_Device(device), m_Resources(device.GetIndirectCountResources())
{
    MTL::Device* mtlDevice = device.GetMTLDevice();
    if (mtlDevice != nullptr)
    {
        m_TranslatedFence = mtlDevice->newFence();
        m_ConsumedFence = mtlDevice->newFence();
    }
    if (mtlDevice != nullptr && device.UsesMetal4())
    {
        MTL4::ArgumentTableDescriptor* descriptor = MTL4::ArgumentTableDescriptor::alloc()->init();
        descriptor->setMaxBufferBindCount(1);
        NS::Error* error = nullptr;
        m_TranslateTable = mtlDevice->newArgumentTable(descriptor, &error);
        descriptor->release();
    }
}

MetalIndirectCountEncoder::~MetalIndirectCountEncoder()
{
    ReleaseArena();
    // Command buffers retain the fences they encode, so releasing here is safe
    // while one of them is still in flight.
    if (m_TranslatedFence != nullptr)
    {
        m_TranslatedFence->release();
    }
    if (m_ConsumedFence != nullptr)
    {
        m_ConsumedFence->release();
    }
    if (m_TranslateTable != nullptr)
    {
        m_TranslateTable->release();
    }
}

void MetalIndirectCountEncoder::BeginCommandBuffer()
{
    ReleaseArena();
    m_State = TranslationState::None;
    m_Segments.clear();
    m_TranslationWholeDraws = 0;
    m_SkippedDraws = 0;
    m_SkippedRecordSlots = 0;
    m_EncoderExecutedCommands = false;
    m_CommandsAwaitConsumption = false;
}

void MetalIndirectCountEncoder::InvalidateTranslation()
{
    if (m_State == TranslationState::Open)
    {
        m_State = TranslationState::Sealed;
    }
}

void MetalIndirectCountEncoder::CloseTranslation()
{
    if (m_State == TranslationState::None)
    {
        return;
    }
    if (!m_Segments.empty())
    {
        const size_t bytes = m_Segments.size() * sizeof(MetalIndirectCountSegment);
        const MetalIndirectCommandArena::UploadRange segments = m_Arena->AllocateUpload(bytes);
        MetalIndirectCountTranslation translation{};
        if (segments.Buffer != nullptr)
        {
            std::memcpy(segments.Data, m_Segments.data(), bytes);
            translation.ThreadgroupCount[0] = static_cast<uint32_t>(m_Segments.size());
            translation.SegmentCount = static_cast<uint32_t>(m_Segments.size());
            translation.SegmentsAddress = segments.GpuAddress;
        }
        else
        {
            // The empty translation runs no command of the pass. A draw that
            // was cut short is already counted; its encoded records count here.
            m_SkippedDraws += m_TranslationWholeDraws;
            for (const MetalIndirectCountSegment& segment : m_Segments)
            {
                m_SkippedRecordSlots += segment.CommandCount;
            }
        }
        std::memcpy(m_Translation.Data, &translation, sizeof(translation));
    }
    m_Segments.clear();
    m_TranslationWholeDraws = 0;
    m_State = TranslationState::None;
}

void MetalIndirectCountEncoder::PrepareRenderPass(MTL::CommandBuffer* commandBuffer, MTL::Fence* producerFence)
{
    if (m_State == TranslationState::Open)
    {
        return;
    }
    CloseTranslation();
    EncodeTranslation(commandBuffer, producerFence);
}

MTL::ComputePipelineState* MetalIndirectCountEncoder::BeginTranslation()
{
    if (m_Resources == nullptr || !m_Resources->IsAvailable() || m_TranslatedFence == nullptr ||
        m_ConsumedFence == nullptr)
    {
        return nullptr;
    }
    MTL::ComputePipelineState* pipeline = m_Resources->GetTranslatePipeline();
    if (pipeline == nullptr)
    {
        return nullptr;
    }
    if (m_Arena == nullptr)
    {
        m_Arena = m_Resources->AcquireArena();
    }
    else
    {
        // Safe once the previous pass has passed its vertex stage: the
        // translation waits on m_ConsumedFence before it writes.
        m_Arena->ReuseCommands();
    }
    m_Translation = m_Arena->AllocateUpload(sizeof(MetalIndirectCountTranslation));
    if (m_Translation.Buffer == nullptr)
    {
        return nullptr;
    }
    const MetalIndirectCountTranslation empty{};
    std::memcpy(m_Translation.Data, &empty, sizeof(empty));
    return pipeline;
}

void MetalIndirectCountEncoder::EncodeTranslation(MTL::CommandBuffer* commandBuffer, MTL::Fence* producerFence)
{
    MTL::ComputePipelineState* pipeline = BeginTranslation();
    if (pipeline == nullptr)
    {
        return;
    }
    MTL::ComputeCommandEncoder* encoder = commandBuffer->computeCommandEncoder(); // autoreleased
    if (encoder == nullptr)
    {
        Logger::Log::Error("MetalIndirectCountEncoder: failed to create the translate encoder");
        return;
    }
    static NS::String* const kLabel =
        NS::String::string("GE Indirect Count Translate", NS::UTF8StringEncoding)->retain();
    encoder->setLabel(kLabel);
    if (producerFence != nullptr)
    {
        encoder->waitForFence(producerFence);
    }
    if (m_CommandsAwaitConsumption)
    {
        encoder->waitForFence(m_ConsumedFence);
        m_CommandsAwaitConsumption = false;
    }
    m_Device.DeclareIndirectArgumentReads(encoder);
    encoder->setComputePipelineState(pipeline);
    encoder->setBuffer(m_Translation.Buffer, m_Translation.Offset, 0);
    encoder->dispatchThreadgroups(m_Translation.Buffer, m_Translation.Offset,
                                  MTL::Size(MetalIndirectCountResources::kTranslateThreads, 1, 1));
    encoder->updateFence(m_TranslatedFence);
    encoder->endEncoding();
#if GE_DEBUG_INSTRUMENTATION
    ++m_TranslationCount;
#endif
    m_State = TranslationState::Open;
}

void MetalIndirectCountEncoder::EncodeTranslation(MTL4::CommandBuffer* commandBuffer, Metal4EncoderFences& fences,
                                                  MTL::Stages queueStages)
{
    MTL::ComputePipelineState* pipeline = m_TranslateTable != nullptr ? BeginTranslation() : nullptr;
    if (pipeline == nullptr)
    {
        return;
    }
    MTL4::ComputeCommandEncoder* encoder = commandBuffer->computeCommandEncoder(); // autoreleased
    if (encoder == nullptr)
    {
        Logger::Log::Error("MetalIndirectCountEncoder: failed to create the translate encoder");
        return;
    }
    static NS::String* const kLabel =
        NS::String::string("GE Indirect Count Translate", NS::UTF8StringEncoding)->retain();
    encoder->setLabel(kLabel);
    fences.BeginEncoder();
    // The pass's barriers name the draw records and counts: the fences wait for their writers.
    fences.Flush(encoder, MTL::StageDispatch);
    if (queueStages != 0)
        encoder->barrierAfterQueueStages(queueStages, MTL::StageDispatch, MTL4::VisibilityOptionDevice);
    if (m_CommandsAwaitConsumption)
    {
        encoder->waitForFence(m_ConsumedFence, MTL::StageDispatch);
        m_CommandsAwaitConsumption = false;
    }
    m_TranslateTable->setAddress(m_Translation.GpuAddress, 0);
    encoder->setArgumentTable(m_TranslateTable);
    encoder->setComputePipelineState(pipeline);
    encoder->dispatchThreadgroups(m_Translation.GpuAddress,
                                  MTL::Size(MetalIndirectCountResources::kTranslateThreads, 1, 1));
    encoder->updateFence(m_TranslatedFence, MTL::StageDispatch);
    fences.EndEncoder(encoder, MTL::StageDispatch);
    encoder->endEncoding();
#if GE_DEBUG_INSTRUMENTATION
    ++m_TranslationCount;
#endif
    m_State = TranslationState::Open;
}

void MetalIndirectCountEncoder::PrepareRenderPass(MTL4::CommandBuffer* commandBuffer, Metal4EncoderFences& fences,
                                                  MTL::Stages queueStages)
{
    if (m_State == TranslationState::Open)
    {
        return;
    }
    CloseTranslation();
    EncodeTranslation(commandBuffer, fences, queueStages);
}

bool MetalIndirectCountEncoder::BeginDraw()
{
    if (m_State == TranslationState::None)
    {
        static bool s_Logged = false;
        if (!s_Logged)
        {
            Logger::Log::Error("MetalCommandList::DrawIndexedIndirectCount: no translation for this render pass "
                               "(indirect-count resources unavailable, or Metal refused the translation's memory); "
                               "the draw is skipped and counted in IDevice::GetSkippedIndirectDrawCount");
            s_Logged = true;
        }
        return false;
    }
    m_State = TranslationState::Sealed;
    return true;
}

MetalIndirectCommandArena::UploadRange MetalIndirectCountEncoder::AppendDirectSegment(const Draw& draw)
{
    // Keep the GPU-written count authoritative: unused records are zeroed in a
    // private range instead of replaying the caller's trailing records or
    // reading the count back to the CPU.
    const MetalIndirectCommandArena::UploadRange arguments =
        m_Arena->AllocateUpload(static_cast<size_t>(draw.MaxDrawCount) * kMetalDrawRecordBytes);
    if (arguments.Buffer == nullptr)
    {
        return arguments;
    }
    MetalIndirectCountSegment segment{};
    segment.RecordsAddress = draw.Records->buffer->gpuAddress() + draw.RecordsOffset;
    segment.CountAddress = draw.Count->buffer->gpuAddress() + draw.CountOffset;
    segment.MaxDrawCount = draw.MaxDrawCount;
    segment.CommandCount = draw.MaxDrawCount;
    segment.RecordStride = draw.RecordStride;
    segment.OutputRecordsAddress = arguments.GpuAddress;
    m_Segments.push_back(segment);
    return arguments;
}

bool MetalIndirectCountEncoder::AppendCommandSegments(
    const Draw& draw,
    const std::function<void(const MetalIndirectCommandArena::CommandRange&,
                             const MetalIndirectCommandArena::UploadRange&)>& encodeExecute)
{
    // One execute per page-sized run of records; the translation writes each
    // run's range, so runs past the count execute nothing.
    uint32_t firstRecord = 0;
    while (firstRecord < draw.MaxDrawCount)
    {
        // Records from firstRecord on run nothing when Metal refuses memory;
        // the runs already encoded still draw.
        const MetalIndirectCommandArena::CommandRange commands =
            m_Arena->AllocateCommands(draw.MaxDrawCount - firstRecord);
        if (commands.CommandBuffer == nullptr)
        {
            CountSkippedDraw(draw.MaxDrawCount - firstRecord);
            return false;
        }
        const MetalIndirectCommandArena::UploadRange range =
            m_Arena->AllocateUpload(sizeof(MTL::IndirectCommandBufferExecutionRange));
        if (range.Buffer == nullptr)
        {
            CountSkippedDraw(draw.MaxDrawCount - firstRecord);
            return false;
        }
        // Overwritten by the translation; an empty range until then.
        const MTL::IndirectCommandBufferExecutionRange emptyRange{commands.FirstCommand, 0};
        std::memcpy(range.Data, &emptyRange, sizeof(emptyRange));

        MetalIndirectCountSegment segment{};
        segment.CommandBuffer = commands.CommandBuffer->gpuResourceID();
        segment.RecordsAddress = draw.Records->buffer->gpuAddress() + draw.RecordsOffset +
                                 static_cast<uint64_t>(firstRecord) * draw.RecordStride;
        segment.CountAddress = draw.Count->buffer->gpuAddress() + draw.CountOffset;
        segment.IndexBufferAddress = draw.Indices->gpuAddress();
        segment.RangeAddress = range.GpuAddress;
        segment.FirstCommand = commands.FirstCommand;
        segment.MaxDrawCount = draw.MaxDrawCount;
        segment.FirstRecord = firstRecord;
        segment.CommandCount = commands.CommandCount;
        segment.RecordStride = draw.RecordStride;
        segment.IndexType = static_cast<uint32_t>(draw.IndexType);
        segment.PrimitiveType = static_cast<uint32_t>(draw.PrimitiveType);
        m_Segments.push_back(segment);

        encodeExecute(commands, range);
        firstRecord += commands.CommandCount;
    }
    if (draw.MaxDrawCount > 0)
    {
        ++m_TranslationWholeDraws;
    }
    return true;
}

bool MetalIndirectCountEncoder::EncodeDraw(MTL::RenderCommandEncoder* encoder, const Draw& draw)
{
    if (!BeginDraw())
    {
        CountSkippedDraw(draw.MaxDrawCount);
        return false;
    }
    if (!m_EncoderExecutedCommands)
    {
        // Metal may hoist a render encoder's fence waits to its start, which
        // is equally correct here: draws encoded before this one do not read
        // the translation.
        encoder->waitForFence(m_TranslatedFence, MTL::RenderStageVertex);
        m_EncoderExecutedCommands = true;
    }
    if (draw.UseDirectDraws)
    {
        const MetalIndirectCommandArena::UploadRange arguments = AppendDirectSegment(draw);
        if (arguments.Buffer == nullptr)
        {
            CountSkippedDraw(draw.MaxDrawCount);
            return false;
        }
        for (uint32_t i = 0; i < draw.MaxDrawCount; ++i)
        {
            encoder->drawIndexedPrimitives(draw.PrimitiveType, draw.IndexType, draw.Indices, 0,
                                           arguments.Buffer,
                                           arguments.Offset + static_cast<size_t>(i) * kMetalDrawRecordBytes);
        }
        if (draw.MaxDrawCount > 0)
        {
            ++m_TranslationWholeDraws;
        }
#if GE_DEBUG_INSTRUMENTATION
        m_DirectDrawCallCount += draw.MaxDrawCount;
#endif
        return true;
    }
    return AppendCommandSegments(draw, [encoder](const MetalIndirectCommandArena::CommandRange& commands,
                                                 const MetalIndirectCommandArena::UploadRange& range) {
        encoder->executeCommandsInBuffer(commands.CommandBuffer, range.Buffer, range.Offset);
    });
}

bool MetalIndirectCountEncoder::EncodeDraw(MTL4::RenderCommandEncoder* encoder, const Draw& draw)
{
    if (!BeginDraw())
    {
        CountSkippedDraw(draw.MaxDrawCount);
        return false;
    }
    if (!m_EncoderExecutedCommands)
    {
        encoder->waitForFence(m_TranslatedFence, MTL::StageVertex);
        m_EncoderExecutedCommands = true;
    }
    if (draw.UseDirectDraws)
    {
        const MetalIndirectCommandArena::UploadRange arguments = AppendDirectSegment(draw);
        if (arguments.Buffer == nullptr)
        {
            CountSkippedDraw(draw.MaxDrawCount);
            return false;
        }
        const MTL::GPUAddress indices = draw.Indices->gpuAddress();
        for (uint32_t i = 0; i < draw.MaxDrawCount; ++i)
        {
            encoder->drawIndexedPrimitives(draw.PrimitiveType, draw.IndexType, indices, draw.Indices->length(),
                                           arguments.GpuAddress + static_cast<uint64_t>(i) * kMetalDrawRecordBytes);
        }
        if (draw.MaxDrawCount > 0)
        {
            ++m_TranslationWholeDraws;
        }
#if GE_DEBUG_INSTRUMENTATION
        m_DirectDrawCallCount += draw.MaxDrawCount;
#endif
        return true;
    }
    return AppendCommandSegments(draw, [encoder](const MetalIndirectCommandArena::CommandRange& commands,
                                                 const MetalIndirectCommandArena::UploadRange& range) {
        encoder->executeCommandsInBuffer(commands.CommandBuffer, range.GpuAddress);
    });
}

void MetalIndirectCountEncoder::EndRenderEncoder(MTL::RenderCommandEncoder* encoder)
{
    if (!m_EncoderExecutedCommands)
    {
        return;
    }
    // Commands are consumed by the vertex stage; the next translation may
    // reuse their pages once it is done, while fragments still shade.
    encoder->updateFence(m_ConsumedFence, MTL::RenderStageVertex);
    m_EncoderExecutedCommands = false;
    m_CommandsAwaitConsumption = true;
}

void MetalIndirectCountEncoder::FinishCommandBuffer(MTL::CommandBuffer* commandBuffer)
{
    CloseTranslation();
    if (m_SkippedDraws != 0)
    {
        m_Device.AddSkippedIndirectDraws(m_SkippedDraws, m_SkippedRecordSlots);
        m_SkippedDraws = 0;
        m_SkippedRecordSlots = 0;
    }
    if (m_Arena != nullptr)
    {
        m_Resources->CommitResidency();
        // The handler keeps the pool alive past a device shutdown that races the command buffer's completion.
        // Goes to Metal as a block: AddCompletedHandler/std::function would heap-allocate its captures at each submit.
        std::shared_ptr<MetalIndirectCountResources> resources = m_Resources;
        MetalIndirectCommandArena* arena = m_Arena;
        commandBuffer->addCompletedHandler(^(MTL::CommandBuffer*) { resources->ReleaseArena(arena); });
        m_Arena = nullptr;
    }
    m_EncoderExecutedCommands = false;
    m_CommandsAwaitConsumption = false;
}

void MetalIndirectCountEncoder::EndRenderEncoder(MTL4::RenderCommandEncoder* encoder)
{
    if (!m_EncoderExecutedCommands)
    {
        return;
    }
    encoder->updateFence(m_ConsumedFence, MTL::StageVertex);
    m_EncoderExecutedCommands = false;
    m_CommandsAwaitConsumption = true;
}

void MetalIndirectCountEncoder::FinishCommandBuffer(std::vector<std::function<void()>>& completionHandlers)
{
    CloseTranslation();
    if (m_SkippedDraws != 0)
    {
        m_Device.AddSkippedIndirectDraws(m_SkippedDraws, m_SkippedRecordSlots);
        m_SkippedDraws = 0;
        m_SkippedRecordSlots = 0;
    }
    if (m_Arena != nullptr)
    {
        m_Resources->CommitResidency();
        std::shared_ptr<MetalIndirectCountResources> resources = m_Resources;
        MetalIndirectCommandArena* arena = m_Arena;
        completionHandlers.push_back([resources, arena]() { resources->ReleaseArena(arena); });
        m_Arena = nullptr;
    }
    m_EncoderExecutedCommands = false;
    m_CommandsAwaitConsumption = false;
}

void MetalIndirectCountEncoder::CountSkippedDraw(uint64_t recordSlots)
{
    ++m_SkippedDraws;
    m_SkippedRecordSlots += recordSlots;
}

void MetalIndirectCountEncoder::ReleaseArena()
{
    if (m_Arena != nullptr)
    {
        m_Resources->ReleaseArena(m_Arena);
        m_Arena = nullptr;
    }
}

} // namespace Rendering
} // namespace GameEngine
