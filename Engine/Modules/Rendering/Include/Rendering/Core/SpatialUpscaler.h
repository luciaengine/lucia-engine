#pragma once

#include "Rendering/Core/Device.h"
#include "Rendering/Core/Handle.h"

#include <cstdint>

namespace GameEngine::Rendering
{

class CommandList;

/// Color space of the spatial upscaler's input and output textures.
enum class SpatialUpscalerColorMode : uint8_t
{
    Perceptual = 0,
    Linear = 1,
    HDR = 2,
};

/// The fixed shape of a spatial upscaler: its input/output extents, texture formats, and color mode.
/// A change of any field needs a new upscaler.
struct SpatialUpscalerDesc
{
    uint32_t InputWidth = 0;
    uint32_t InputHeight = 0;
    uint32_t OutputWidth = 0;
    uint32_t OutputHeight = 0;
    TextureFormat ColorFormat = TextureFormat::R16G16B16A16_FLOAT;
    TextureFormat OutputFormat = TextureFormat::R16G16B16A16_FLOAT;
    SpatialUpscalerColorMode ColorMode = SpatialUpscalerColorMode::HDR;

    bool operator==(const SpatialUpscalerDesc&) const = default;
};

/// The inputs of one spatially upscaled frame. Color is at the input extent; Output is at the
/// output extent.
struct SpatialUpscalerFrame
{
    TextureHandle Color;
    TextureHandle Output;
};

/// A spatial upscaler that the GPU vendor provides (MetalFX on Apple GPUs), for one view.
/// IDevice::CreateSpatialUpscaler makes one.
class ISpatialUpscaler
{
  public:
    virtual ~ISpatialUpscaler() = default;

    virtual const SpatialUpscalerDesc& GetDesc() const = 0;

    /// Records the spatial upscale of @p frame into @p cmd, in the order of the commands around it.
    /// The textures must have the usages the device requires for an upscaler. Returns false if this
    /// frame's output is unavailable.
    virtual bool Encode(CommandList& cmd, const SpatialUpscalerFrame& frame) = 0;
};

} // namespace GameEngine::Rendering
