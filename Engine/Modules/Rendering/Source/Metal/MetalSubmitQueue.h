#pragma once

#include "Metal4/Metal4Recording.h"
#include "Types/InlineVector.h"

#include <Metal/Metal.hpp>
#include <QuartzCore/QuartzCore.hpp>
#include <dispatch/dispatch.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace GameEngine
{
namespace Rendering
{
class MetalDevice;

// Holds each submit on the CPU until its waits are met and commits it in FIFO order (to an
// MTLCommandQueue, or an MTL4CommandQueue on the Metal 4 path): an encoded wait stalls every later
// buffer on the queue and deadlocks when its signal is submitted later, which the timeline contract
// allows. A submit whose waits are met commits inline when the FIFO is idle; a held one commits
// from a shared event listener.
class MetalSubmitQueue
{
  public:
    struct EventSignal
    {
        MTL::SharedEvent* Event = nullptr;
        uint64_t Value = 0;
    };

    struct Submit
    {
        // Shared with completion; the submit owns the buffer's retained reference. Exactly one of
        // Buffer (Metal 3) and Recording (Metal 4) is set.
        struct TrackedBuffer
        {
            MTL::CommandBuffer* Buffer = nullptr;
            std::unique_ptr<Metal4Recording> Recording;
            uint32_t FrameSlot = 0;
            dispatch_semaphore_t FrameSemaphore = nullptr;
            bool OnGraphicsQueue = false;
            std::atomic<bool> RetirementClaimed{false};
        };
        InlineVector<EventSignal, 8> Waits;                 // retained
        std::vector<std::shared_ptr<TrackedBuffer>> Buffers; // retained, uncommitted
        InlineVector<EventSignal, 8> Signals;               // retained
        // For a copy on the presentation queue, the retained command buffer owns this event.
        dispatch_queue_t PresentWorker = nullptr;
        NS::SharedPtr<CA::MetalLayer> PresentLayer;
        NS::SharedPtr<MTL::Texture> PresentSource;
        MTL::Event* PresentReady = nullptr;
        uint64_t PresentValue = 0;
        // Uncapped immediate-mode Metal 4 present copy: not registered in m_SlotInFlightCbs so
        // frame-slot recycling does not stall on Core Animation's 60 Hz drawable pace.
        MTL::CommandBuffer* ImmediatePresentCopy = nullptr; // retained
        std::function<void()> OnImmediatePresentCancelled;
        // Direct Metal 4 presentation waits before rendering and signals after it.
        CA::MetalDrawable* DrawableWait = nullptr;    // retained
        CA::MetalDrawable* DrawablePresent = nullptr; // retained
        NS::SharedPtr<MTL::CommandQueue> PresentQueue;
        double PresentMinDurationSeconds = 0.0;
        bool PresentDisplaySync = true;
        bool SteamOverlaySyncFollowup = false;
        // False for a frame-end buffer (present or finalize): it takes no timeline value, as Vulkan's offscreen frame end.
        bool AdvancesTimeline = true;
        uint64_t TimelineValue = 0; // set by Enqueue; zero when the submit signals no timeline value
    };

    ~MetalSubmitQueue();

    // With a timeline event (retained), each submit with buffers takes the next value in FIFO order and its last
    // buffer signals it on the GPU. When no committed timeline buffer is in flight and a value was not signalled
    // (a buffer that ended in error), the CPU sets the event to the newest committed value.
    void Start(MTL::CommandQueue* queue, MetalDevice& device, MTL::SharedEvent* timeline = nullptr);
    void Start(MTL4::CommandQueue* queue, MetalDevice& device, MTL::SharedEvent* timeline = nullptr);
    // Blocks until every held submit has been committed. It does not wait for the GPU: a completed handler that runs
    // later touches only the timeline state it shares, which keeps the event alive.
    void Stop();
    // Test only: the next timeline submit does not encode its GPU signal, as a buffer that ends in error.
    void SkipNextTimelineSignalForTesting();
    // Takes ownership of the submit's retained references.
    void Enqueue(Submit&& submit);
    // Blocks until every queued submit has been committed.
    void Flush();
    // Cancels every currently held submit without waiting for unmet events (used on device failure).
    void CancelAllHeld();
    // Concise diagnostic summary of held/committing state and the front unmet wait, if any.
    std::string DescribePendingState() const;
    // The timeline value of the newest enqueued submit. It is kept across Stop and Start.
    uint64_t LastTimelineValue() const { return m_LastTimelineValue.load(std::memory_order_acquire); }

  private:
    static void Cancel(MetalDevice& device, Submit& submit);

    struct TimelineState;
    struct State;

    // Made by Start and released by Stop. The listener's notification block holds a reference too.
    std::shared_ptr<State> m_State;
    std::atomic<uint64_t> m_LastTimelineValue{0}; // written under the state's mutex
};

} // namespace Rendering
} // namespace GameEngine
