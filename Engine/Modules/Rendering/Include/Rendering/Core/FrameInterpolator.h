#pragma once

#include "Rendering/Core/Device.h"
#include "Rendering/Core/Handle.h"

#include <cstdint>

namespace GameEngine::Rendering
{

class CommandList;

/// Fixed shape of a device-backed optical frame interpolator (MTLFXFrameInterpolator on Apple GPUs).
struct FrameInterpolatorDesc
{
    uint32_t InputWidth = 0;
    uint32_t InputHeight = 0;
    uint32_t OutputWidth = 0;
    uint32_t OutputHeight = 0;
    TextureFormat ColorFormat = TextureFormat::R16G16B16A16_FLOAT;
    TextureFormat OutputFormat = TextureFormat::R16G16B16A16_FLOAT;
    TextureFormat DepthFormat = TextureFormat::D32_FLOAT;
    TextureFormat MotionFormat = TextureFormat::R16G16_FLOAT;
    TextureFormat UiFormat = TextureFormat::Unknown;

    bool operator==(const FrameInterpolatorDesc&) const = default;
};

/// Per-frame inputs for IFrameInterpolator::Encode.
struct FrameInterpolatorFrame
{
    TextureHandle Color;
    TextureHandle PrevColor;
    TextureHandle Depth;
    TextureHandle Motion;
    TextureHandle Output;
    TextureHandle UiTexture;
    float DeltaTime = 1.0f / 60.0f;
    float NearPlane = 0.1f;
    float FarPlane = 1000.0f;
    float FieldOfViewRadians = 1.0471976f;
    float AspectRatio = 16.0f / 9.0f;
    float JitterX = 0.0f;
    float JitterY = 0.0f;
    float MotionScaleX = 1.0f;
    float MotionScaleY = 1.0f;
    bool IsUiComposited = false;
    bool Reset = false;
    bool DepthReversed = true;
};

/// Device-backed frame interpolator generating an intermediate frame between PrevColor and Color.
class IFrameInterpolator
{
  public:
    virtual ~IFrameInterpolator() = default;

    virtual const FrameInterpolatorDesc& GetDesc() const = 0;

    /// Records frame interpolation for @p frame into @p cmd.
    virtual bool Encode(CommandList& cmd, const FrameInterpolatorFrame& frame) = 0;
};

} // namespace GameEngine::Rendering
