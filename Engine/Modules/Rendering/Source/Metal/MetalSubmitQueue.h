#pragma once

#include "Metal4/Metal4Recording.h"

#include <Metal/Metal.hpp>
#include <QuartzCore/QuartzCore.hpp>
#include <dispatch/dispatch.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace GameEngine
{
namespace Rendering
{
class MetalDevice;

// FIFO deferred-commit worker for one command queue: an MTLCommandQueue, or an MTL4CommandQueue on
// the Metal 4 path.
//
// Metal encodes semaphore waits at queue granularity: an encodeWait stalls
// every later command buffer on that queue until the event is signaled, and
// deadlocks outright when the matching signal is submitted later on the same
// queue (the engine's timeline-semaphore contract allows wait-before-signal
// submission order). Holding command buffers back on the CPU until their
// waits are satisfied keeps the hardware queues stall-free — the same
// strategy MoltenVK uses for VkSemaphore waits.
//
// Submissions with no waits commit inline when the FIFO is idle, so the
// common path stays synchronous.
class MetalSubmitQueue
{
  public:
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
        std::vector<std::pair<MTL::SharedEvent*, uint64_t>> Waits;   // retained
        std::vector<std::shared_ptr<TrackedBuffer>> Buffers;      // retained, uncommitted
        std::vector<std::pair<MTL::SharedEvent*, uint64_t>> Signals; // retained
        // Metal 4 only. The queue waits for the drawable before the buffers, and signals and
        // presents it after them.
        CA::MetalDrawable* DrawableWait = nullptr;    // retained
        CA::MetalDrawable* DrawablePresent = nullptr; // retained
    };

    ~MetalSubmitQueue();

    void Start(MTL::CommandQueue* queue, MetalDevice& device);
    void Start(MTL4::CommandQueue* queue, MetalDevice& device);
    // Cancels deferred work, then joins the worker.
    void Stop();
    // Takes ownership of the submit's retained references.
    void Enqueue(Submit&& submit);
    // Blocks until every queued submit has been committed.
    void Flush();

  private:
    void StartWorker(MetalDevice& device);
    void Run();
    // Holds the worker until every CPU-side wait of `submit` is signaled. False when the device
    // failed or the queue shuts down first.
    bool WaitForEvents(Submit& submit);
    void Execute(Submit& submit);
    void ExecuteMetal4(Submit& submit);
    void Cancel(Submit& submit);

    MTL::CommandQueue* m_Queue = nullptr;
    MTL4::CommandQueue* m_Metal4Queue = nullptr;
    MetalDevice* m_Device = nullptr;
    std::thread m_Thread;
    std::mutex m_Mutex;
    std::condition_variable m_WorkCv;
    std::condition_variable m_IdleCv;
    std::deque<Submit> m_Pending;
    bool m_Busy = false;
    std::atomic<bool> m_ShutdownRequested{false};
};

} // namespace Rendering
} // namespace GameEngine
