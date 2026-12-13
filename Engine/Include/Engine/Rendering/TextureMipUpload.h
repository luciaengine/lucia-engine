#pragma once

#include "Rendering/Core/Device.h"

#include <cstdint>

namespace GameEngine
{

struct TextureCookSettings;

// Creates a persistent 2D texture from tightly packed RGBA pixels with the cook's mip
// chain (ComputeTextureCookMipCount) and uploads every level. A texture that arrives
// without a cooked container still has to minify through trilinear levels, or it
// aliases into sparkle (a surface) or stair steps (a UI icon drawn smaller than its
// raster). The chain is built by the cook's own builder (BuildTextureCookMipChain)
// under `cookSettings`, so a raw upload filters like the cooked artifact that may
// later replace it.
// `gpuFormat` is RGBA8_UNORM or RGBA8_SRGB (4 bytes per texel), or R16G16B16A16_FLOAT
// (8 bytes per texel, IEEE half floats, filtered as floats). `srgb` selects the builder's
// sRGB, alpha-weighted filter and is refused with the half-float format. Failure destroys
// any new texture, returns an invalid handle, and sets outLevels to zero (1 when no
// resampler is compiled in).
Rendering::TextureHandle UploadRgbaWithMips(Rendering::IDevice* device,
                                            const uint8_t* rgba, uint32_t width, uint32_t height,
                                            Rendering::TextureFormat gpuFormat,
                                            const TextureCookSettings& cookSettings,
                                            bool srgb, const char* debugName,
                                            const char* stagingName, uint32_t& outLevels);

} // namespace GameEngine
