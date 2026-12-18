#pragma once

#include "Components/AssetRef.h"
#include "Types/Types.h"

namespace GameEngine::Components
{

// World-aligned projection plane of an authored runtime virtual texture volume.
enum class RuntimeVirtualTextureProjection : int32
{
    XZ = 0,
    XY = 1,
    YZ = 2,
};

inline constexpr uint32 kRuntimeVirtualTextureVolumeMaxLayers = 4u;
inline constexpr int32 kRuntimeVirtualTextureConstantWeightChannel = -1;

// An authored runtime virtual texture volume: a transformed unit cube whose world-aligned bounds
// hold up to four weighted albedo layers projected into a page cache. The weight map supplies the
// constant coverage of the layers; an optional splat channel modulates one layer per texel.
struct RuntimeVirtualTextureVolume
{
    bool Enabled = true;
    RuntimeVirtualTextureProjection Projection = RuntimeVirtualTextureProjection::XZ;

    uint32 PageCountX = 4u;
    uint32 PageCountY = 4u;
    uint32 MaxMipLevels = 8u;
    uint32 PhysicalPages = 32u;

    TextureRef WeightMap{};
    TextureRef Layers[kRuntimeVirtualTextureVolumeMaxLayers]{};
    float32 LayerTiling[kRuntimeVirtualTextureVolumeMaxLayers] = {1.0f, 1.0f, 1.0f, 1.0f};
    float32 LayerWeight[kRuntimeVirtualTextureVolumeMaxLayers] = {1.0f, 1.0f, 1.0f, 1.0f};
    // -1 reads the layer weight as a constant. 0..3 multiplies it by the weight map's red, green,
    // blue or alpha channel.
    int32 LayerWeightChannel[kRuntimeVirtualTextureVolumeMaxLayers] = {
        kRuntimeVirtualTextureConstantWeightChannel, kRuntimeVirtualTextureConstantWeightChannel,
        kRuntimeVirtualTextureConstantWeightChannel, kRuntimeVirtualTextureConstantWeightChannel};
};

} // namespace GameEngine::Components
