#pragma once

#include "Rendering/Core/Device.h"
#include "Rendering/Core/Handle.h"

#include <cstdint>

namespace GameEngine::Rendering
{

class CommandList;

/// The fixed shape of a temporal upscaler: its input and output extents and texture formats. A change
/// of any field needs a new upscaler, which starts without history.
struct TemporalUpscalerDesc
{
    uint32_t InputWidth = 0;
    uint32_t InputHeight = 0;
    uint32_t OutputWidth = 0;
    uint32_t OutputHeight = 0;
    TextureFormat ColorFormat = TextureFormat::R16G16B16A16_FLOAT;
    TextureFormat DepthFormat = TextureFormat::D32_FLOAT;
    TextureFormat MotionFormat = TextureFormat::R16G16_FLOAT;
    TextureFormat OutputFormat = TextureFormat::R16G16B16A16_FLOAT;
    /// Optional reactive mask texture format; TextureFormat::Unknown disables the reactive mask.
    TextureFormat ReactiveMaskFormat = TextureFormat::Unknown;

    bool operator==(const TemporalUpscalerDesc&) const = default;
};

/// The inputs of one upscaled frame. Color, depth and motion are at the input extent; the output is at
/// the output extent. Depth is reverse-Z.
struct TemporalUpscalerFrame
{
    TextureHandle Color;
    TextureHandle Depth;
    TextureHandle Motion;
    TextureHandle Output;
    /// 1x1 R16_FLOAT: the exposure the display applies to Color / PreExposure. The upscaler blends in
    /// that exposed space, so fine detail keeps its brightness. Invalid: an exposure of 1.
    TextureHandle Exposure;
    /// Optional reactive mask at the input extent; invalid leaves reactive weighting inactive.
    TextureHandle ReactiveMask;
    /// How far this frame's projection jitter moved the image, in input pixels, +X right and +Y
    /// down: a surface at unjittered position p is drawn at p + (JitterX, JitterY).
    float JitterX = 0.0f;
    float JitterY = 0.0f;
    /// Multiplies a motion texel into input pixels, previous position minus current position.
    float MotionScaleX = 1.0f;
    float MotionScaleY = 1.0f;
    /// The scale the color was multiplied by. The upscaler divides by it before it blends history,
    /// and its output is at the same scale.
    float PreExposure = 1.0f;
    float FrameTimeMilliseconds = 0.0f;
    float CameraNearMeters = 0.0f;
    float CameraFarMeters = 0.0f;
    float VerticalFovRadians = 0.0f;
    /// Discards the history: a camera cut, or the first frame.
    bool Reset = false;
};

/// A temporal upscaler that the GPU vendor provides (MetalFX on Apple GPUs), for one view. It keeps
/// its own history. IDevice::CreateTemporalUpscaler makes one.
class ITemporalUpscaler
{
  public:
    virtual ~ITemporalUpscaler() = default;

    virtual const TemporalUpscalerDesc& GetDesc() const = 0;

    /// Requires depth in an ordinary sampled R32_FLOAT texture, independent of the scene depth layout.
    virtual bool RequiresPreparedDepth() const { return false; }

    /// Records the upscale of @p frame into @p cmd, in the order of the commands around it. The
    /// textures must have the usages the device requires for an upscaler (TextureUsage::RenderTarget
    /// on the output). Returns false if this frame's output is unavailable.
    virtual bool Encode(CommandList& cmd, const TemporalUpscalerFrame& frame) = 0;
};

} // namespace GameEngine::Rendering
