#include "MetalSubmitQueue.h"
#include "MetalDevice.h"

#include "Logger/Logger.h"

namespace GameEngine
{
namespace Rendering
{

namespace
{
constexpr uint64_t kWaitSliceMs = 1000;
constexpr int kWaitWarnAfterSlices = 5;
} // namespace

MetalSubmitQueue::~MetalSubmitQueue()
{
    Stop();
}

void MetalSubmitQueue::Start(MTL::CommandQueue* queue, MetalDevice& device)
{
    m_Queue = queue;
    StartWorker(device);
}

void MetalSubmitQueue::Start(MTL4::CommandQueue* queue, MetalDevice& device)
{
    m_Metal4Queue = queue;
    StartWorker(device);
}

void MetalSubmitQueue::StartWorker(MetalDevice& device)
{
    m_Device = &device;
    m_ShutdownRequested = false;
    m_Thread = std::thread([this]() { Run(); });
}

void MetalSubmitQueue::Stop()
{
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (!m_Thread.joinable())
        {
            return;
        }
        m_ShutdownRequested = true;
    }
    m_WorkCv.notify_all();
    m_Thread.join();
}

void MetalSubmitQueue::Enqueue(Submit&& submit)
{
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        // Inline fast path: nothing pending and nothing to wait on — commit
        // synchronously (under the lock so a concurrent Enqueue can't reorder).
        if (m_Pending.empty() && !m_Busy && submit.Waits.empty())
        {
            Execute(submit);
            return;
        }
        m_Pending.push_back(std::move(submit));
    }
    m_WorkCv.notify_one();
}

void MetalSubmitQueue::Flush()
{
    std::unique_lock<std::mutex> lock(m_Mutex);
    m_IdleCv.wait(lock, [this]() { return m_Pending.empty() && !m_Busy; });
}

void MetalSubmitQueue::Run()
{
    for (;;)
    {
        Submit submit;
        {
            std::unique_lock<std::mutex> lock(m_Mutex);
            m_WorkCv.wait(lock, [this]() { return m_ShutdownRequested || !m_Pending.empty(); });
            if (m_Pending.empty())
            {
                return;
            }
            submit = std::move(m_Pending.front());
            m_Pending.pop_front();
            m_Busy = true;
        }
        Execute(submit);
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_Busy = false;
        }
        m_IdleCv.notify_all();
    }
}

bool MetalSubmitQueue::WaitForEvents(Submit& submit)
{
    for (auto& [event, value] : submit.Waits)
    {
        int slices = 0;
        for (;;)
        {
            if (m_ShutdownRequested || m_Device->GetDeviceHealth() != DeviceHealth::Healthy)
            {
                return false;
            }
            if (event->waitUntilSignaledValue(value, kWaitSliceMs))
                break;
            if (++slices == kWaitWarnAfterSlices)
            {
                Logger::Log::Warning("MetalSubmitQueue: still waiting on event value {} after {}s",
                                     value, slices);
            }
        }
    }
    return !m_ShutdownRequested && m_Device->GetDeviceHealth() == DeviceHealth::Healthy;
}

void MetalSubmitQueue::Execute(Submit& submit)
{
    const NS::SharedPtr<NS::AutoreleasePool> autoreleasePool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
    if (!WaitForEvents(submit))
    {
        Cancel(submit);
        return;
    }
    if (m_Metal4Queue != nullptr)
    {
        ExecuteMetal4(submit);
        return;
    }
    for (auto& tracked : submit.Buffers)
    {
        if (tracked->OnGraphicsQueue)
            m_Device->EncodeGraphicsTimelineSignal(tracked->Buffer);
        tracked->Buffer->commit();
        tracked->Buffer->release();
    }
    if (!submit.Signals.empty() && m_Queue != nullptr)
    {
        MTL::CommandBuffer* signalBuffer = m_Queue->commandBuffer();
        if (signalBuffer != nullptr)
        {
            m_Device->TrackFrameCommandBuffer(signalBuffer);
            for (auto& [event, value] : submit.Signals)
            {
                signalBuffer->encodeSignalEvent(event, value);
            }
            signalBuffer->commit();
        }
        else
        {
            m_Device->RecordSubmissionFailure();
        }
        for (auto& [event, value] : submit.Signals)
        {
            event->release();
        }
    }
    for (auto& [event, value] : submit.Waits)
        event->release();
    submit.Waits.clear();
    submit.Buffers.clear();
    submit.Signals.clear();
}

void MetalSubmitQueue::ExecuteMetal4(Submit& submit)
{
    if (submit.DrawableWait != nullptr)
    {
        m_Metal4Queue->wait(submit.DrawableWait);
        submit.DrawableWait->release();
        submit.DrawableWait = nullptr;
    }
    for (auto& tracked : submit.Buffers)
    {
        m_Device->CommitTrackedRecording(m_Metal4Queue, tracked);
    }
    for (auto& [event, value] : submit.Signals)
    {
        m_Metal4Queue->signalEvent(event, value);
        event->release();
    }
    if (submit.DrawablePresent != nullptr)
    {
        m_Metal4Queue->signalDrawable(submit.DrawablePresent);
        submit.DrawablePresent->present();
        submit.DrawablePresent->release();
        submit.DrawablePresent = nullptr;
    }
    for (auto& [event, value] : submit.Waits)
        event->release();
    submit.Waits.clear();
    submit.Buffers.clear();
    submit.Signals.clear();
}

void MetalSubmitQueue::Cancel(Submit& submit)
{
    for (auto& tracked : submit.Buffers)
    {
        if (!tracked->RetirementClaimed.exchange(true, std::memory_order_acq_rel))
        {
            m_Device->RetireTrackedCommandBuffer(*tracked, nullptr);
        }
        if (tracked->Buffer != nullptr)
            tracked->Buffer->release();
        if (tracked->Recording != nullptr)
            m_Device->RecycleRecording(*tracked->Recording);
    }
    for (CA::MetalDrawable* drawable : {submit.DrawableWait, submit.DrawablePresent})
    {
        if (drawable != nullptr)
            drawable->release();
    }
    submit.DrawableWait = nullptr;
    submit.DrawablePresent = nullptr;
    for (auto& [event, value] : submit.Waits)
        event->release();
    for (auto& [event, value] : submit.Signals)
        event->release();
    submit.Buffers.clear();
    submit.Waits.clear();
    submit.Signals.clear();
}

} // namespace Rendering
} // namespace GameEngine
