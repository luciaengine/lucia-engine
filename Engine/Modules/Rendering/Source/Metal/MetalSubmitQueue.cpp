#include "MetalSubmitQueue.h"
#include "MetalCompletedHandler.h"
#include "MetalDevice.h"

#include "Logger/Logger.h"

#include <cassert>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <format>
#include <mutex>
#include <utility>

namespace GameEngine
{
namespace Rendering
{

namespace
{
constexpr std::chrono::seconds kWaitSlice{1};
constexpr int kWaitWarnAfterSlices = 5;

// The first wait whose event has not reached its value, or null when every wait is met.
const MetalSubmitQueue::EventSignal* FirstUnmetWait(const MetalSubmitQueue::Submit& submit)
{
    for (const MetalSubmitQueue::EventSignal& wait : submit.Waits)
    {
        if (wait.Event->signaledValue() < wait.Value)
        {
            return &wait;
        }
    }
    return nullptr;
}
} // namespace

// The timeline bookkeeping that the queue and its completed handlers share. Each handler keeps it
// alive, so a handler that runs after Stop touches only this state. It holds a reference to the event.
struct MetalSubmitQueue::TimelineState
{
    explicit TimelineState(MTL::SharedEvent* event) : Event(event->retain()) {}
    ~TimelineState() { Event->release(); }

    void OnBufferCompleted();

    std::mutex Mutex;
    MTL::SharedEvent* Event = nullptr;
    uint32_t BuffersInFlight = 0; // committed timeline buffers whose handler has not run
    uint64_t CommittedValue = 0;
    bool SkipNextSignal = false;
};

void MetalSubmitQueue::TimelineState::OnBufferCompleted()
{
    std::lock_guard<std::mutex> lock(Mutex);
    if (--BuffersInFlight != 0u)
    {
        return;
    }
    // No committed timeline buffer is in flight, so no GPU signal can land between this read and this set,
    // and the value only goes up. A value that its buffer did not signal is reached here.
    if (Event->signaledValue() < CommittedValue)
    {
        Event->setSignaledValue(CommittedValue);
    }
}

// The held submits and what commits them. At most one notification is armed: for the first unmet wait of the front
// submit. Its block holds a reference, so a block that runs after Stop touches only this state.
struct MetalSubmitQueue::State
{
    State(MTL::CommandQueue* queue, MTL4::CommandQueue* metal4Queue, MetalDevice* device, MTL::SharedEvent* timeline);
    ~State() { Listener->release(); }

    void Commit(Submit& submit);
    // On the listener's queue: commits the front submits whose waits are met, then arms the next unmet wait. It holds
    // the mutex only to take a submit, never across a commit, so an Enqueue never waits for a commit made here.
    static void CommitReady(const std::shared_ptr<State>& state);
    static void Arm(const std::shared_ptr<State>& state, const EventSignal& wait);

    MTL::CommandQueue* Queue = nullptr;
    MTL4::CommandQueue* Metal4Queue = nullptr;
    MetalDevice* Device = nullptr;
    // Shared with the completed handlers of the timeline buffers. Lock order: Mutex, then its mutex.
    std::shared_ptr<TimelineState> Timeline;
    MTL::SharedEventListener* Listener = nullptr; // runs the notification blocks on the dispatch queue that it owns
    std::mutex Mutex;
    std::condition_variable IdleCv;
    std::deque<Submit> Held;
    bool Committing = false; // a notification block commits a submit that it took from Held
};

MetalSubmitQueue::State::State(MTL::CommandQueue* queue, MTL4::CommandQueue* metal4Queue, MetalDevice* device,
                               MTL::SharedEvent* timeline)
    : Queue(queue),
      Metal4Queue(metal4Queue),
      Device(device),
      Timeline(timeline != nullptr ? std::make_shared<TimelineState>(timeline) : nullptr),
      Listener(MTL::SharedEventListener::alloc()->init())
{
}

MetalSubmitQueue::~MetalSubmitQueue()
{
    Stop();
}

void MetalSubmitQueue::Start(MTL::CommandQueue* queue, MetalDevice& device, MTL::SharedEvent* timeline)
{
    m_State = std::make_shared<State>(queue, nullptr, &device, timeline);
}

void MetalSubmitQueue::Start(MTL4::CommandQueue* queue, MetalDevice& device, MTL::SharedEvent* timeline)
{
    m_State = std::make_shared<State>(nullptr, queue, &device, timeline);
}

void MetalSubmitQueue::Stop()
{
    Flush();
    m_State.reset();
}

void MetalSubmitQueue::SkipNextTimelineSignalForTesting()
{
    assert(m_State != nullptr && "MetalSubmitQueue::SkipNextTimelineSignalForTesting runs only between Start and Stop");
    std::lock_guard<std::mutex> lock(m_State->Mutex);
    if (m_State->Timeline == nullptr)
    {
        return;
    }
    std::lock_guard<std::mutex> timelineLock(m_State->Timeline->Mutex);
    m_State->Timeline->SkipNextSignal = true;
}

void MetalSubmitQueue::Enqueue(Submit&& submit)
{
    assert(m_State != nullptr && "MetalSubmitQueue::Enqueue runs only between Start and Stop");
    if (m_State->Device->GetDeviceHealth() != DeviceHealth::Healthy)
    {
        Cancel(*m_State->Device, submit);
        return;
    }
    EventSignal unmet;
    {
        std::unique_lock<std::mutex> lock(m_State->Mutex);
        // Values are taken under the lock, so value order is commit order and the GPU signals them in order.
        if (m_State->Timeline != nullptr && submit.AdvancesTimeline && !submit.Buffers.empty())
        {
            submit.TimelineValue = m_LastTimelineValue.load(std::memory_order_relaxed) + 1u;
            m_LastTimelineValue.store(submit.TimelineValue, std::memory_order_release);
        }
        // Behind a held submit, or one that a notification block commits, a submit waits its turn in FIFO order.
        if (!m_State->Held.empty() || m_State->Committing)
        {
            m_State->Held.push_back(std::move(submit));
            return;
        }
        // Inline fast path: an idle FIFO and no unmet wait.
        const EventSignal* wait = FirstUnmetWait(submit);
        if (wait == nullptr)
        {
            m_State->Committing = true;
            lock.unlock();
            m_State->Commit(submit);
            State::CommitReady(m_State);
            return;
        }
        unmet = *wait;
        m_State->Held.push_back(std::move(submit));
    }
    State::Arm(m_State, unmet);
}

void MetalSubmitQueue::Flush()
{
    if (m_State == nullptr)
    {
        return;
    }
    State& state = *m_State;
    std::deque<Submit> cancelled;
    {
        std::unique_lock<std::mutex> lock(state.Mutex);
        int slices = 0;
        while (!state.IdleCv.wait_for(lock, kWaitSlice, [&state]() {
            return (state.Held.empty() && !state.Committing) ||
                   state.Device->GetDeviceHealth() != DeviceHealth::Healthy;
        }))
        {
            const EventSignal* wait = state.Held.empty() ? nullptr : FirstUnmetWait(state.Held.front());
            if (++slices == kWaitWarnAfterSlices && wait != nullptr)
            {
                Logger::Log::Warning("MetalSubmitQueue: still waiting on event value {} after {}s", wait->Value,
                                     slices);
            }
        }
        if (state.Device->GetDeviceHealth() != DeviceHealth::Healthy && !state.Held.empty())
        {
            cancelled.swap(state.Held);
        }
    }
    for (Submit& submit : cancelled)
    {
        Cancel(*state.Device, submit);
    }
}

void MetalSubmitQueue::CancelAllHeld()
{
    std::shared_ptr<State> state = m_State;
    if (state == nullptr)
    {
        return;
    }
    std::deque<Submit> cancelled;
    {
        std::lock_guard<std::mutex> lock(state->Mutex);
        cancelled.swap(state->Held);
        if (!cancelled.empty())
        {
            state->IdleCv.notify_all();
        }
    }
    for (Submit& submit : cancelled)
    {
        Cancel(*state->Device, submit);
    }
}

std::string MetalSubmitQueue::DescribePendingState() const
{
    std::shared_ptr<State> state = m_State;
    if (state == nullptr)
    {
        return "stopped";
    }
    std::lock_guard<std::mutex> lock(state->Mutex);
    if (state->Held.empty() && !state->Committing)
    {
        return "idle";
    }
    if (const EventSignal* wait = state->Held.empty() ? nullptr : FirstUnmetWait(state->Held.front()))
    {
        return std::format("held={} committing={} frontWait={}/{}", state->Held.size(), state->Committing,
                           wait->Event->signaledValue(), wait->Value);
    }
    return std::format("held={} committing={}", state->Held.size(), state->Committing);
}

void MetalSubmitQueue::State::CommitReady(const std::shared_ptr<State>& state)
{
    std::unique_lock<std::mutex> lock(state->Mutex);
    while (!state->Held.empty())
    {
        if (state->Device->GetDeviceHealth() != DeviceHealth::Healthy)
        {
            Submit submit = std::move(state->Held.front());
            state->Held.pop_front();
            state->Committing = true;
            lock.unlock();
            Cancel(*state->Device, submit);
            lock.lock();
            continue;
        }
        if (const EventSignal* wait = FirstUnmetWait(state->Held.front()))
        {
            const EventSignal unmet = *wait;
            state->Committing = false;
            lock.unlock();
            Arm(state, unmet);
            return;
        }
        Submit submit = std::move(state->Held.front());
        state->Held.pop_front();
        state->Committing = true;
        lock.unlock();
        state->Commit(submit);
        lock.lock();
    }
    state->Committing = false;
    state->IdleCv.notify_all();
}

void MetalSubmitQueue::State::Arm(const std::shared_ptr<State>& state, const EventSignal& wait)
{
    // Metal runs the block on the listener's queue once the event reaches the value, also when it already has.
    std::shared_ptr<State> held = state;
    wait.Event->notifyListener(state->Listener, wait.Value, ^(MTL::SharedEvent*, uint64_t) { CommitReady(held); });
}

void MetalSubmitQueue::State::Commit(Submit& submit)
{
    // Commit runs on the thread that calls Enqueue, or in a notification block on the listener's queue. Of the calling
    // threads, only the one that began the frame has a pool, until it ends. This pool releases the signal buffer.
    const NS::SharedPtr<NS::AutoreleasePool> autoreleasePool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
    if (Device->GetDeviceHealth() != DeviceHealth::Healthy)
    {
        Cancel(*Device, submit);
        return;
    }
    for (const EventSignal& wait : submit.Waits)
    {
        wait.Event->release();
    }
    if (Metal4Queue != nullptr)
    {
        if (submit.PresentReady != nullptr)
        {
            // The FIFO orders this signal after the scene, even behind deferred waits.
            Metal4Queue->signalEvent(submit.PresentReady, submit.PresentValue);
            auto* copy = submit.ImmediatePresentCopy != nullptr ? submit.ImmediatePresentCopy
                                                                : submit.Buffers.front()->Buffer;
            // The serial worker preserves presentation order. On the display-sync path the tracked
            // copy retires the frame slot and semaphore; on the immediate path its own completion
            // handler releases the mailbox state without blocking frame-slot recycling.
            auto layer = submit.PresentLayer;
            auto source = submit.PresentSource;
            auto presentQueue = submit.PresentQueue;
            const double minDuration = submit.PresentMinDurationSeconds;
            const bool displaySync = submit.PresentDisplaySync;
            const bool overlaySyncFollowup = submit.SteamOverlaySyncFollowup;
            dispatch_async(submit.PresentWorker, ^{
                const auto pool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
                auto* drawable = layer->nextDrawable();
                auto* target = drawable ? drawable->texture() : nullptr;
                if (target && source->width() == target->width() && source->height() == target->height() &&
                    source->pixelFormat() == target->pixelFormat())
                {
                    if (auto* blit = copy->blitCommandEncoder())
                    {
                        blit->copyFromTexture(source.get(), target);
                        blit->endEncoding();
                        if (displaySync && minDuration > 0.0)
                            copy->presentDrawableAfterMinimumDuration(drawable, minDuration);
                        else
                            copy->presentDrawable(drawable);
                    }
                }
                copy->commit();
                if (overlaySyncFollowup && presentQueue.get() != nullptr)
                {
                    if (MTL::CommandBuffer* followup = presentQueue->commandBuffer())
                    {
                        static NS::String* const kOverlaySyncLabel =
                            NS::String::string("GE Overlay Sync", NS::UTF8StringEncoding)->retain();
                        followup->setLabel(kOverlaySyncLabel);
                        followup->commit();
                    }
                }
                copy->release();
            });
            submit.PresentLayer.reset();
            submit.PresentSource.reset();
            submit.PresentQueue.reset();
            submit.PresentReady = nullptr;
            submit.PresentValue = 0;
            submit.PresentWorker = nullptr;
            submit.ImmediatePresentCopy = nullptr;
            submit.OnImmediatePresentCancelled = nullptr;
            submit.PresentMinDurationSeconds = 0.0;
            submit.PresentDisplaySync = true;
            submit.SteamOverlaySyncFollowup = false;
            submit.Waits.Clear();
            submit.Buffers.clear();
            submit.Signals.Clear();
            return;
        }
        bool skipTimelineSignal = false;
        if (submit.TimelineValue != 0u && Timeline != nullptr)
        {
            TimelineState& timeline = *Timeline;
            {
                std::lock_guard<std::mutex> lock(timeline.Mutex);
                ++timeline.BuffersInFlight;
                timeline.CommittedValue = submit.TimelineValue;
                skipTimelineSignal = std::exchange(timeline.SkipNextSignal, false);
            }
            if (!submit.Buffers.empty() && submit.Buffers.back()->Recording != nullptr)
            {
                std::shared_ptr<TimelineState> shared = Timeline;
                submit.Buffers.back()->Recording->CompletionHandlers.push_back(
                    [shared]() { shared->OnBufferCompleted(); });
            }
            else
            {
                Timeline->OnBufferCompleted();
            }
        }
        if (submit.DrawableWait != nullptr)
        {
            Metal4Queue->wait(submit.DrawableWait);
            submit.DrawableWait->release();
            submit.DrawableWait = nullptr;
        }
        for (auto& tracked : submit.Buffers)
        {
            Device->CommitTrackedRecording(Metal4Queue, tracked);
        }
        if (submit.TimelineValue != 0u && Timeline != nullptr && !skipTimelineSignal)
        {
            Metal4Queue->signalEvent(Timeline->Event, submit.TimelineValue);
        }
        for (const EventSignal& signal : submit.Signals)
        {
            Metal4Queue->signalEvent(signal.Event, signal.Value);
            signal.Event->release();
        }
        if (submit.DrawablePresent != nullptr)
        {
            Metal4Queue->signalDrawable(submit.DrawablePresent);
            if (submit.PresentDisplaySync && submit.PresentMinDurationSeconds > 0.0)
                submit.DrawablePresent->presentAfterMinimumDuration(submit.PresentMinDurationSeconds);
            else
                submit.DrawablePresent->present();
            submit.DrawablePresent->release();
            submit.DrawablePresent = nullptr;
        }
        submit.Waits.Clear();
        submit.Buffers.clear();
        submit.Signals.Clear();
        return;
    }
    if (submit.TimelineValue != 0u)
    {
        // Commit runs one submit at a time in value order, so the committed value only goes up.
        TimelineState& timeline = *Timeline;
        bool skipSignal = false;
        {
            std::lock_guard<std::mutex> lock(timeline.Mutex);
            ++timeline.BuffersInFlight;
            timeline.CommittedValue = submit.TimelineValue;
            skipSignal = std::exchange(timeline.SkipNextSignal, false);
        }
        MTL::CommandBuffer* last = submit.Buffers.back()->Buffer;
        if (!skipSignal)
        {
            last->encodeSignalEvent(timeline.Event, submit.TimelineValue);
        }
        AddCompletedHandler(last, [shared = Timeline](MTL::CommandBuffer*) { shared->OnBufferCompleted(); });
    }
    for (auto& tracked : submit.Buffers)
    {
        tracked->Buffer->commit();
        tracked->Buffer->release();
    }
    if (!submit.Signals.Empty() && Queue != nullptr)
    {
        MTL::CommandBuffer* signalBuffer = Queue->commandBuffer();
        if (signalBuffer != nullptr)
        {
            Device->TrackFrameCommandBuffer(signalBuffer);
            for (const EventSignal& signal : submit.Signals)
            {
                signalBuffer->encodeSignalEvent(signal.Event, signal.Value);
            }
            signalBuffer->commit();
        }
        else
        {
            Device->RecordSubmissionFailure();
        }
        for (const EventSignal& signal : submit.Signals)
        {
            signal.Event->release();
        }
    }
    submit.Waits.Clear();
    submit.Buffers.clear();
    submit.Signals.Clear();
}

void MetalSubmitQueue::Cancel(MetalDevice& device, Submit& submit)
{
    for (auto& tracked : submit.Buffers)
    {
        if (!tracked->RetirementClaimed.exchange(true, std::memory_order_acq_rel))
        {
            device.RetireTrackedCommandBuffer(*tracked, nullptr);
        }
        if (tracked->Buffer != nullptr)
            tracked->Buffer->release();
        if (tracked->Recording != nullptr)
            device.RecycleRecording(*tracked->Recording);
    }
    for (CA::MetalDrawable* drawable : {submit.DrawableWait, submit.DrawablePresent})
    {
        if (drawable != nullptr)
            drawable->release();
    }
    submit.DrawableWait = nullptr;
    submit.DrawablePresent = nullptr;
    for (const EventSignal& wait : submit.Waits)
        wait.Event->release();
    for (const EventSignal& signal : submit.Signals)
        signal.Event->release();
    if (submit.ImmediatePresentCopy != nullptr)
    {
        if (submit.OnImmediatePresentCancelled)
            submit.OnImmediatePresentCancelled();
        submit.ImmediatePresentCopy->release();
        submit.ImmediatePresentCopy = nullptr;
        submit.OnImmediatePresentCancelled = nullptr;
    }
    submit.PresentLayer.reset();
    submit.PresentSource.reset();
    submit.PresentQueue.reset();
    submit.PresentReady = nullptr;
    submit.PresentValue = 0;
    submit.PresentWorker = nullptr;
    submit.PresentMinDurationSeconds = 0.0;
    submit.PresentDisplaySync = true;
    submit.SteamOverlaySyncFollowup = false;
    submit.Buffers.clear();
    submit.Waits.Clear();
    submit.Signals.Clear();
}

} // namespace Rendering
} // namespace GameEngine
