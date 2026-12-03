#pragma once

#include <Metal/Metal.hpp>

#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

namespace GameEngine::Rendering
{

class Metal4Context;

/// The GPU work one Metal 4 command list recorded: one allocator and one or more command buffers.
/// A GPU event wait or signal inside the list ends a segment, because a Metal 4 command buffer has
/// no event commands of its own: the queue waits before the next segment and signals after the
/// previous one, which keeps the point in the list where the event acts.
struct Metal4Recording
{
    struct Segment
    {
        MTL4::CommandBuffer* CommandBuffer = nullptr;                  // pool-owned
        std::vector<std::pair<MTL::Event*, uint64_t>> WaitsBefore;     // retained
        std::vector<std::pair<MTL::Event*, uint64_t>> SignalsAfter;    // retained
    };

    MTL4::CommandAllocator* Allocator = nullptr; // pool-owned
    std::vector<Segment> Segments;
    /// One fence per encoder, in encoder order. Pool-owned.
    std::vector<MTL::Fence*> EncoderFences;
    /// Run once the GPU has completed every segment, or when the recording is dropped uncommitted.
    std::vector<std::function<void()>> CompletionHandlers;

    /// Runs the completion handlers, releases the events and returns the allocator, the command
    /// buffers and the fences to `context`. Call once, after the GPU has completed the segments or when they were
    /// never committed.
    void Recycle(Metal4Context& context);
};

} // namespace GameEngine::Rendering
