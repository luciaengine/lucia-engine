#pragma once

#include "Mathematics/RectInt.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Types/Color.h"

#include <cstdint>
#include <optional>

namespace GameEngine::Rendering
{
class IDevice;
struct PipelineFormatKey;
}

namespace GameEngine::Rendering::Passes
{

/// How the view's image combines with what the destination holds inside the rect.
enum class ViewCompositeBlend : uint8_t
{
    /// The image replaces the destination.
    Replace,
    /// The image goes over the destination with premultiplied alpha: src + dst * (1 - src.a).
    PremultipliedOver,
};

/// One view's image written into a rect of a destination. Rects are in destination pixels, with row 0 the
/// first row in memory. The destination format converts on write: a UNORM target quantizes, an _SRGB target
/// encodes in hardware, a float target stores the linear value.
struct ViewCompositeParamsRG
{
    /// Single sample. The pass samples all of it, linear and clamped, so it stretches to the viewport.
    RenderGraph::RGTexture Source{};
    /// Single sample, RenderTarget usage. Not the source. The pass writes mip 0; other mips are not touched.
    RenderGraph::RGTexture Destination{};
    /// The rect the image fills. It can reach past the destination: the part outside is not drawn.
    Mathematics::RectInt Viewport{};
    /// The pass writes only inside this rect: the clear and the image. Empty: the viewport.
    Mathematics::RectInt Scissor{};
    /// The destination keeps the GL row order: its row 0 holds the bottom row of the image.
    bool FlipRows = false;
    ViewCompositeBlend Blend = ViewCompositeBlend::Replace;
    /// Cleared before the image is written: the scissor rect when Scissor is set, else the whole destination.
    std::optional<ColorLinear> Clear{};
};

/// Declares the composite. Invalid, with one error that names the pass, when the parameters are refused (an
/// invalid texture, the source as the destination, a multisampled source or destination, or a viewport
/// that leaves nothing of the destination to write) or the shader package does not load.
RenderGraph::RGPass AddViewCompositePassRG(RenderGraph::RGFrame& frame, const ViewCompositeParamsRG& params,
                                           const char* passName = "ViewComposite");

/// Interns and requests the view-composite graphics pipeline(s) ahead of record.
void RequestViewCompositePipelines(IDevice& device, const PipelineFormatKey& formats, ViewCompositeBlend blend,
                                   bool includeReplace = false);

/// Releases the per-device sampler. Safe to call more than once and with a null device.
void CleanupViewCompositePassForDevice(IDevice* device);

} // namespace GameEngine::Rendering::Passes
