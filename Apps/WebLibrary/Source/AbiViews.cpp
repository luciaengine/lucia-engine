// The views a page records for the next frame: ge_frame_view (Apps/WebLibrary/ts/src/abi.ts). The
// next ge_tick draws every recorded view, in record order, and takes them all.

#include "AbiEntities.h"
#include "AbiErrors.h"
#include "AbiLifecycle.h"
#include "AbiRenderResources.h"
#include "WebLibraryApplication.h"

#include "Components/Rendering/Camera.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "Engine/Hosting/HostViews.h"

#include <emscripten/emscripten.h>

#include <cstdint>
#include <string_view>

namespace
{

/// The view clears its destination to `Clear` first. Without it, the view composites over what the destination holds.
constexpr uint32_t kFrameViewClears = 1u << 0;
constexpr uint32_t kMultisampledTargetSamples = 4;

/// One view of the next frame as the ABI describes it, 72 bytes, the last 4 unused. Rects are x, y, width and height
/// in destination pixels, row 0 first in memory: a render target's row 0 is the bottom of its image, the canvas's
/// the top.
struct PageFrameView
{
    uint64_t Camera = 0;   ///< The entity whose Camera draws the view.
    uint32_t Target = 0;   ///< The page texture handle of a render target; 0 draws into the canvas.
    uint32_t Flags = 0;    ///< kFrameViewClears or 0.
    int32_t Viewport[4] = {};
    int32_t Scissor[4] = {}; ///< A width or a height of 0: no scissor.
    float Clear[4] = {};     ///< Linear RGBA.
    uint32_t Samples = 1;    ///< A render target's view: 1 or 4. A canvas view takes its camera's anti-aliasing.
};
static_assert(sizeof(PageFrameView) == 72, "PageFrameView is the ABI's 72-byte block");

} // namespace

using namespace GameEngine;
using namespace GameEngine::WebLibrary;

extern "C"
{

/// Records one view of the next frame from a 72-byte PageFrameView block. Views draw in record order, so a view
/// samples what an earlier view of the frame wrote into a render target.
EMSCRIPTEN_KEEPALIVE int32_t ge_frame_view(const PageFrameView* view)
{
    constexpr std::string_view kCall = "ge_frame_view";
    const AbiCallScope scope(kCall);
    if (scope.Refused())
        return kFailed;
    if (!view)
    {
        SetLastError("{} needs a view block.", kCall);
        return kFailed;
    }
    if ((view->Flags & ~kFrameViewClears) != 0)
    {
        SetLastError("{}: flags {} name no option; 1 clears the destination, 0 composites over it.", kCall,
                     view->Flags);
        return kFailed;
    }
    const Mathematics::RectInt viewport{view->Viewport[0], view->Viewport[1], view->Viewport[2], view->Viewport[3]};
    if (viewport.Width <= 0 || viewport.Height <= 0)
    {
        SetLastError("{}: the viewport {}x{} is empty; give it a width and a height.", kCall, viewport.Width,
                     viewport.Height);
        return kFailed;
    }
    const Mathematics::RectInt scissor{view->Scissor[0], view->Scissor[1], view->Scissor[2], view->Scissor[3]};
    if (scissor.Width < 0 || scissor.Height < 0)
    {
        SetLastError("{}: the scissor {}x{} has a negative size.", kCall, scissor.Width, scissor.Height);
        return kFailed;
    }
    if (view->Target != 0 && view->Samples != 1 && view->Samples != kMultisampledTargetSamples)
    {
        SetLastError("{}: a render target's view draws at 1 or 4 samples, not {}.", kCall, view->Samples);
        return kFailed;
    }

    ECS::World* world = WorldForCall(kCall);
    ECS::EntityHandle camera;
    if (!world || !ResolveEntity(*world, view->Camera, kCall, camera))
        return kFailed;
    if (!world->HasComponent<Components::Camera>(camera))
    {
        SetLastError("{}: entity {} has no Camera.", kCall, camera.ToString());
        return kFailed;
    }
    HostViewRecord record{};
    record.Camera = camera;
    if (view->Target != 0)
    {
        record.Target = PageRenderTarget(view->Target, kCall);
        if (!record.Target.IsValid())
            return kFailed;
    }
    WebLibraryApplication* application = GetRunningApplication();
    HostViews* views = application ? application->GetHostViews() : nullptr;
    if (!views)
    {
        SetLastError("{} needs the renderer that ge_create brings up.", kCall);
        return kFailed;
    }
    record.Viewport = viewport;
    if (!scissor.IsEmpty())
        record.Scissor = scissor;
    if ((view->Flags & kFrameViewClears) != 0)
        record.Clear = ColorLinear{view->Clear[0], view->Clear[1], view->Clear[2], view->Clear[3]};
    record.Samples = view->Samples;
    views->Record(record);
    return kOk;
}

} // extern "C"
