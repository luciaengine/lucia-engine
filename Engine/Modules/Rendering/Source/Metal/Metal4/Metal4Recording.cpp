#include "Metal4Recording.h"

#include "Metal4Context.h"

namespace GameEngine::Rendering
{

void Metal4Recording::Recycle(Metal4Context& context)
{
    for (std::function<void()>& handler : CompletionHandlers)
    {
        handler();
    }
    CompletionHandlers.clear();
    for (Segment& segment : Segments)
    {
        for (auto& [event, value] : segment.WaitsBefore)
        {
            event->release();
        }
        for (auto& [event, value] : segment.SignalsAfter)
        {
            event->release();
        }
        context.ReleaseCommandBuffer(segment.CommandBuffer);
    }
    Segments.clear();
    for (MTL::Fence* fence : EncoderFences)
    {
        context.ReleaseFence(fence);
    }
    EncoderFences.clear();
    context.ReleaseAllocator(Allocator);
    Allocator = nullptr;
}

} // namespace GameEngine::Rendering
