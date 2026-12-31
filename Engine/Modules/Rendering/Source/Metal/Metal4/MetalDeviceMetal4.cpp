// MetalDevice members of the Metal 4 command path: queues, submission, present and uploads.

#include "../MetalDevice.h"

#include "../MetalCompletedHandler.h"
#include "../MetalSwapchain.h"
#include "Metal4Context.h"
#include "Metal4Recording.h"

#include "Logger/Logger.h"

#include <algorithm>
#include <mutex>

namespace GameEngine::Rendering
{

namespace
{
// Completion state shared by the feedback handlers of one recording's segments.
struct RecordingCompletion
{
    explicit RecordingCompletion(size_t segmentCount) : Pending(segmentCount) {}

    std::atomic<size_t> Pending;
    std::mutex Mutex;
    bool Failed = false;
    double GpuEndTime = 0.0;
};

void LogSegmentFailure(MTL4::CommandBuffer* commandBuffer, NS::Error* error)
{
    NS::String* label = commandBuffer != nullptr ? commandBuffer->label() : nullptr;
    Logger::Log::Error("MetalDevice: Metal 4 command buffer '{}' failed on the GPU: {}",
                       label != nullptr ? label->utf8String() : "unnamed",
                       error->localizedDescription() != nullptr ? error->localizedDescription()->utf8String()
                                                                : "unknown error");
}
} // namespace

bool MetalDevice::InitializeMetal4()
{
    auto context = std::make_shared<Metal4Context>(m_Device);
    if (!context->Initialize())
    {
        return false;
    }
    m_Metal4 = std::move(context);
    MTL::SharedEvent* graphicsTimeline = nullptr;
    {
        std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
        if (const MetalSemaphore* sem = m_Semaphores.Get(ToGeneric(m_GraphicsTimeline)))
            graphicsTimeline = sem->event;
    }
    m_GraphicsSubmitQueue.Start(m_Metal4->GetQueue(QueueType::Graphics), *this, graphicsTimeline);
    m_ComputeSubmitQueue.Start(m_Metal4->GetQueue(QueueType::Compute), *this);
    m_TransferSubmitQueue.Start(m_Metal4->GetQueue(QueueType::Transfer), *this);
    Logger::Log::Info("MetalDevice: Metal 4 command path enabled (GE_METAL_DISABLE_METAL4=1 selects Metal 3)");
    return true;
}

void MetalDevice::AddAllocationResidency(const MTL::Allocation* allocation)
{
    if (m_Metal4 != nullptr)
    {
        m_Metal4->AddResident(allocation);
    }
}

void MetalDevice::RetireAllocationResidency(const MTL::Allocation* allocation)
{
    if (m_Metal4 == nullptr || allocation == nullptr)
    {
        return;
    }
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    m_DeferredResidencyRemovals[m_FrameIndex.load(std::memory_order_relaxed)].push_back(allocation);
}

void MetalDevice::EnqueueDrawableWait(CA::MetalDrawable* drawable)
{
    if (m_Metal4 == nullptr || drawable == nullptr)
    {
        return;
    }
    drawable->retain();
    MetalSubmitQueue::Submit submit;
    submit.DrawableWait = drawable;
    m_GraphicsSubmitQueue.Enqueue(std::move(submit));
}

std::shared_ptr<MetalSubmitQueue::Submit::TrackedBuffer> MetalDevice::TrackFrameRecording(
    std::unique_ptr<Metal4Recording> recording, QueueType queue, dispatch_semaphore_t frameSemaphore)
{
    if (recording == nullptr)
        return {};
    auto tracked = std::make_shared<MetalSubmitQueue::Submit::TrackedBuffer>();
    tracked->Recording = std::move(recording);
    tracked->FrameSlot = m_FrameIndex.load(std::memory_order_relaxed);
    tracked->FrameSemaphore = frameSemaphore;
    tracked->OnGraphicsQueue = queue == QueueType::Graphics;
    m_SlotInFlightCbs[tracked->FrameSlot].fetch_add(1, std::memory_order_acq_rel);
    if (tracked->OnGraphicsQueue)
        m_GraphicsCbsInFlight.fetch_add(1, std::memory_order_acq_rel);
    return tracked;
}

void MetalDevice::CommitTrackedRecording(MTL4::CommandQueue* queue,
                                         const std::shared_ptr<MetalSubmitQueue::Submit::TrackedBuffer>& tracked)
{
    // New allocations must be resident before the GPU reads them.
    m_Metal4->CommitResidency();
    Metal4Recording& recording = *tracked->Recording;
    if (recording.Segments.empty())
    {
        if (!tracked->RetirementClaimed.exchange(true, std::memory_order_acq_rel))
        {
            recording.Recycle(*m_Metal4);
            RetireTrackedCommandBuffer(*tracked, nullptr);
        }
        return;
    }
    auto completion = std::make_shared<RecordingCompletion>(recording.Segments.size());
    std::shared_ptr<Metal4Context> context = m_Metal4;
    for (Metal4Recording::Segment& segment : recording.Segments)
    {
        for (auto& [event, value] : segment.WaitsBefore)
        {
            queue->wait(event, value);
        }
        MTL4::CommitOptions* options = MTL4::CommitOptions::alloc()->init();
        MTL4::CommandBuffer* commandBuffer = segment.CommandBuffer;
        AddCommitFeedbackHandler(options, [this, tracked, context, completion,
                                           commandBuffer](MTL4::CommitFeedback* feedback) {
            {
                std::lock_guard lock(completion->Mutex);
                if (NS::Error* error = feedback->error())
                {
                    LogSegmentFailure(commandBuffer, error);
                    completion->Failed = true;
                }
                completion->GpuEndTime = std::max(completion->GpuEndTime, feedback->GPUEndTime());
            }
            if (completion->Pending.fetch_sub(1, std::memory_order_acq_rel) != 1)
                return;
            if (tracked->RetirementClaimed.exchange(true, std::memory_order_acq_rel))
                return;
            // Recycled ahead of the retirement, which is what WaitForIdle waits for.
            tracked->Recording->Recycle(*context);
            GpuCompletion result;
            {
                std::lock_guard lock(completion->Mutex);
                result = GpuCompletion{completion->Failed, completion->GpuEndTime};
            }
            RetireTrackedCommandBuffer(*tracked, &result);
        });
        const MTL4::CommandBuffer* commandBuffers[] = {commandBuffer};
        queue->commit(commandBuffers, 1, options);
        options->release();
        for (auto& [event, value] : segment.SignalsAfter)
        {
            queue->signalEvent(event, value);
        }
    }
}

void MetalDevice::SignalGraphicsTimeline(MTL4::CommandQueue* queue)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    MetalSemaphore* sem = m_Semaphores.Get(ToGeneric(m_GraphicsTimeline));
    if (sem == nullptr || sem->event == nullptr)
        return;
    const uint64_t value = ++m_GraphicsTimelineNext;
    queue->signalEvent(sem->event, value);
    m_GraphicsTimelineLastSignalled.store(value, std::memory_order_release);
}

void MetalDevice::RecycleRecording(Metal4Recording& recording)
{
    if (m_Metal4 != nullptr)
        recording.Recycle(*m_Metal4);
}

std::unique_ptr<Metal4Recording> MetalDevice::CreateEmptyRecording(NS::String* label)
{
    auto recording = std::make_unique<Metal4Recording>();
    recording->Allocator = m_Metal4->AcquireAllocator();
    MTL4::CommandBuffer* commandBuffer = m_Metal4->AcquireCommandBuffer();
    if (recording->Allocator == nullptr || commandBuffer == nullptr)
    {
        m_Metal4->ReleaseCommandBuffer(commandBuffer);
        RecycleRecording(*recording);
        return nullptr;
    }
    commandBuffer->beginCommandBuffer(recording->Allocator);
    commandBuffer->setLabel(label);
    commandBuffer->endCommandBuffer();
    recording->Segments.push_back({commandBuffer, {}, {}});
    return recording;
}

void MetalDevice::PresentMetal4(MetalSwapchain& swapchain)
{
    static NS::String* const kPresentLabel = NS::String::string("GE Present", NS::UTF8StringEncoding)->retain();
    if (swapchain.UsesPresentCopy())
    {
        swapchain.m_CopyPending = false;
        MTL::Texture* source = nullptr;
        {
            std::lock_guard lock(m_ResourceMutex);
            const auto* slot = GetMetalTexture(swapchain.GetSlotTexture(swapchain.GetCurrentSlot()));
            source = slot ? slot->texture : nullptr;
        }
        if (!swapchain.m_DisplaySync)
        {
            // Immediate mode (VSync off): pace the GPU/CPU against scene completion, and present
            // through a mailbox copy decoupled from m_SlotInFlightCbs so Core Animation's display
            // refresh never stalls frame-slot recycling.
            static_assert(MetalSwapchain::kImageCount >= kFramesInFlight);
            if (auto recording = CreateEmptyRecording(kPresentLabel))
            {
                MetalSubmitQueue::Submit scene;
                scene.AdvancesTimeline = false;
                scene.Buffers.push_back(TrackFrameRecording(std::move(recording), QueueType::Graphics, m_FrameSemaphore));
                m_GraphicsSubmitQueue.Enqueue(std::move(scene));
            }
            else
            {
                dispatch_semaphore_signal(m_FrameSemaphore);
            }

            if (source != nullptr && swapchain.m_ImmediatePresent)
            {
                auto state = swapchain.m_ImmediatePresent;
                bool expected = false;
                if (state->Busy.compare_exchange_strong(expected, true, std::memory_order_acq_rel))
                {
                    MTL::CommandBuffer* copy = swapchain.m_PresentQueue->commandBuffer();
                    if (!copy)
                    {
                        state->Busy.store(false, std::memory_order_release);
                    }
                    else
                    {
                        auto* ready = swapchain.m_PresentEvent.get();
                        copy->setLabel(kPresentLabel);
                        copy->encodeWait(ready, ++swapchain.m_PresentValue);
                        state->PresentingTexture.store(swapchain.m_CurrentPresentTexture, std::memory_order_release);
                        state->BeginCopy();
                        auto retired = std::make_shared<std::atomic<bool>>(false);
                        AddCompletedHandler(copy, [state, retired](MTL::CommandBuffer*) {
                            if (!retired->exchange(true, std::memory_order_acq_rel))
                                state->ReleaseCopy();
                        });
                        copy->retain();

                        MetalSubmitQueue::Submit submit;
                        submit.AdvancesTimeline = false;
                        submit.PresentWorker = swapchain.m_PresentWorker;
                        submit.PresentLayer = NS::RetainPtr(swapchain.m_Layer);
                        submit.PresentSource = NS::RetainPtr(source);
                        submit.PresentQueue = swapchain.m_PresentQueue;
                        submit.PresentReady = ready;
                        submit.PresentValue = swapchain.m_PresentValue;
                        submit.PresentMinDurationSeconds = swapchain.m_PresentMinDurationSeconds;
                        submit.PresentDisplaySync = swapchain.m_DisplaySync;
                        submit.SteamOverlaySyncFollowup = swapchain.m_SteamOverlayCompatibility;
                        submit.ImmediatePresentCopy = copy;
                        submit.OnImmediatePresentCancelled = [state, retired]() {
                            if (!retired->exchange(true, std::memory_order_acq_rel))
                                state->ReleaseCopy();
                        };
                        m_GraphicsSubmitQueue.Enqueue(std::move(submit));
                    }
                }
            }
        }
        else
        {
            auto* copy = source ? swapchain.m_PresentQueue->commandBuffer() : nullptr;
            if (!copy)
            {
                FinalizeFrameMetal4();
                return;
            }
            auto* ready = swapchain.m_PresentEvent.get();
            copy->setLabel(kPresentLabel);
            copy->encodeWait(ready, ++swapchain.m_PresentValue);
            MetalSubmitQueue::Submit submit;
            submit.AdvancesTimeline = false;
            submit.PresentWorker = swapchain.m_PresentWorker;
            submit.PresentLayer = NS::RetainPtr(swapchain.m_Layer);
            submit.PresentSource = NS::RetainPtr(source);
            submit.PresentQueue = swapchain.m_PresentQueue;
            submit.PresentReady = ready;
            submit.PresentValue = swapchain.m_PresentValue;
            submit.PresentMinDurationSeconds = swapchain.m_PresentMinDurationSeconds;
            submit.PresentDisplaySync = swapchain.m_DisplaySync;
            submit.SteamOverlaySyncFollowup = swapchain.m_SteamOverlayCompatibility;
            submit.Buffers.push_back(TrackFrameCommandBuffer(copy, m_FrameSemaphore));
            copy->retain();
            m_GraphicsSubmitQueue.Enqueue(std::move(submit));
        }
    }
    else
    {
        MetalSubmitQueue::Submit submit;
        submit.AdvancesTimeline = false;
        if (auto recording = CreateEmptyRecording(kPresentLabel))
            submit.Buffers.push_back(TrackFrameRecording(std::move(recording), QueueType::Graphics, m_FrameSemaphore));
        else
            dispatch_semaphore_signal(m_FrameSemaphore);
        submit.DrawablePresent = swapchain.TakeDrawableForPresent();
        submit.PresentMinDurationSeconds = swapchain.m_PresentMinDurationSeconds;
        submit.PresentDisplaySync = swapchain.m_DisplaySync;
        m_GraphicsSubmitQueue.Enqueue(std::move(submit));
    }

    SignalFrameCompletion();
    if (m_FramePool != nullptr)
    {
        m_FramePool->release();
        m_FramePool = nullptr;
    }
}

void MetalDevice::FinalizeFrameMetal4()
{
    static NS::String* const kFinalizeLabel =
        NS::String::string("GE FinalizeFrame", NS::UTF8StringEncoding)->retain();
    if (std::unique_ptr<Metal4Recording> recording = CreateEmptyRecording(kFinalizeLabel))
    {
        MetalSubmitQueue::Submit submit;
        submit.Buffers.push_back(TrackFrameRecording(std::move(recording), QueueType::Graphics, m_FrameSemaphore));
        m_GraphicsSubmitQueue.Enqueue(std::move(submit));
    }
    else
    {
        dispatch_semaphore_signal(m_FrameSemaphore);
    }

    SignalFrameCompletion();
    if (m_FramePool != nullptr)
    {
        m_FramePool->release();
        m_FramePool = nullptr;
    }
}

IDevice::GpuSyncToken MetalDevice::SubmitStagedTextureUploadsMetal4(MTL::Buffer* staging,
                                                                    const TextureUploadRequest* requests,
                                                                    const std::vector<StagedTextureUpload>& regions)
{
    static NS::String* const kUploadLabel =
        NS::String::string("GE Texture Upload", NS::UTF8StringEncoding)->retain();
    auto recording = std::make_unique<Metal4Recording>();
    recording->Allocator = m_Metal4->AcquireAllocator();
    MTL4::CommandBuffer* commandBuffer = m_Metal4->AcquireCommandBuffer();
    recording->Segments.push_back({commandBuffer, {}, {}});
    if (recording->Allocator == nullptr || commandBuffer == nullptr)
    {
        RecycleRecording(*recording);
        staging->release();
        return {};
    }
    // The staging buffer stays resident and alive until a frame slot drains after the upload.
    AddAllocationResidency(staging);
    recording->CompletionHandlers.push_back([this, staging]() {
        RetireAllocationResidency(staging);
        DeferRelease(staging);
    });

    commandBuffer->beginCommandBuffer(recording->Allocator);
    commandBuffer->setLabel(kUploadLabel);
    MTL4::ComputeCommandEncoder* encoder = commandBuffer->computeCommandEncoder();
    for (size_t i = 0; i < regions.size(); ++i)
    {
        const TextureUploadRequest& req = requests[i];
        const StagedTextureUpload& region = regions[i];
        encoder->copyFromBuffer(staging, region.Offset, region.Rows.RowBytes, 0, MTL::Size(req.Width, req.Height, 1),
                                region.Destination.get(), req.ArrayLayer, req.MipLevel, MTL::Origin(0, 0, 0));
    }
    encoder->endEncoding();
    commandBuffer->endCommandBuffer();

    // Assign the timeline value and enqueue in the same order across upload workers.
    std::lock_guard submitLock(m_UploadSubmitMutex);
    if (!m_UploadSemaphore.IsValid())
        m_UploadSemaphore = CreateTimelineSemaphore(0);
    const uint64_t value = ++m_UploadCounter;
    {
        std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
        MetalSemaphore* sem = m_Semaphores.Get(ToGeneric(m_UploadSemaphore));
        if (sem == nullptr || sem->event == nullptr)
        {
            RecycleRecording(*recording);
            return {};
        }
        sem->event->retain();
        recording->Segments.back().SignalsAfter.emplace_back(sem->event, value);
    }
    MetalSubmitQueue::Submit submit;
    submit.Buffers.push_back(TrackFrameRecording(std::move(recording), QueueType::Transfer));
    m_TransferSubmitQueue.Enqueue(std::move(submit));

    GpuSyncToken token{};
    token.sem = m_UploadSemaphore;
    token.value = value;
    return token;
}

} // namespace GameEngine::Rendering
