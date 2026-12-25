#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace GameEngine::Engine::Renderer
{

inline constexpr uint32_t kHeightMaxSlabDimension = 64u;
inline constexpr size_t kHeightMaxSlabTexelCount =
    static_cast<size_t>(kHeightMaxSlabDimension) * static_cast<size_t>(kHeightMaxSlabDimension);

using HeightMaxSlabData = std::array<uint8_t, kHeightMaxSlabTexelCount>;

// Builds a conservative 64x64 R8_UNORM max-height acceleration slab from an RGBA8 height image
// (channel 0 = height in [0, 1]), then applies a toroidal 3x3 max dilation so wrapped lookups
// remain conservative across tile boundaries and cell edges. Invalid inputs return all 255.
HeightMaxSlabData BuildHeightMaxSlabFromRgba8(const uint8_t* rgba, uint32_t width, uint32_t height,
                                              uint32_t strideBytes = 0u);

// Builds a conservative 64x64 R8_UNORM max-height acceleration slab from an RGBA32F height image
// (channel 0 = height clamped to [0, 1]), using ceiling quantization to 8-bit unorm and a
// toroidal 3x3 max dilation. Invalid inputs return all 255.
HeightMaxSlabData BuildHeightMaxSlabFromRgba32f(const float* rgba, uint32_t width, uint32_t height);

// Builds a conservative 64x64 R8_UNORM max-height acceleration slab directly from mip-0 BC4_UNORM
// blocks without full block decompression, followed by a toroidal 3x3 max dilation. Invalid
// inputs return all 255.
HeightMaxSlabData BuildHeightMaxSlabFromBc4(const uint8_t* bc4Blocks, size_t byteCount,
                                            uint32_t width, uint32_t height);

} // namespace GameEngine::Engine::Renderer
