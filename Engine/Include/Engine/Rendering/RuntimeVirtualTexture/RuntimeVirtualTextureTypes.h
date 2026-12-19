#pragma once

#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Types/Types.h"

#include <cstdint>

namespace GameEngine::Engine::Renderer
{

// A runtime virtual texture projects material layers into a world-aligned cache. Each physical
// page stores a square tile with a one-texel gutter on every side so bilinear taps across page
// borders read valid neighboring texels.
inline constexpr uint32 kRuntimeVirtualTexturePageSize = 128u;
inline constexpr uint32 kRuntimeVirtualTextureGutter = 1u;
inline constexpr uint32 kRuntimeVirtualTexturePhysicalSize =
    kRuntimeVirtualTexturePageSize + 2u * kRuntimeVirtualTextureGutter;
inline constexpr uint32 kRuntimeVirtualTextureMaxLayers = 4u;
inline constexpr uint32 kRuntimeVirtualTextureTableMagic = 0x52565454u; // "RVTT"
inline constexpr uint32 kRuntimeVirtualTextureTableHeaderWords = 16u;
inline constexpr uint32 kRuntimeVirtualTextureMipDirectoryWords = 3u;
inline constexpr uint32 kRuntimeVirtualTextureTableSlotMask = 0x00ffffffu;
inline constexpr uint32 kRuntimeVirtualTextureInvalidLayer = 0xffffffffu;
inline constexpr uint32 kRuntimeVirtualTextureMaxRingSlots = 4u;
inline constexpr uint32 kRuntimeVirtualTextureMinTableSlotWords = 256u;

enum class RuntimeVirtualTextureProjection : uint32
{
    XZ = 0,
    XY = 1,
    YZ = 2,
};

struct RuntimeVirtualTextureDesc
{
    Mathematics::Vector3 WorldMin{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 WorldMax{0.0f, 0.0f, 0.0f};
    RuntimeVirtualTextureProjection Projection = RuntimeVirtualTextureProjection::XZ;
    uint32 PageCountX = 1u;
    uint32 PageCountY = 1u;
    uint32 MaxMipLevels = 8u;
    uint32 PhysicalPages = 0u;
    uint32 FramesInFlight = 3u;
    uint32 PageSize = kRuntimeVirtualTexturePageSize;
    uint32 Gutter = kRuntimeVirtualTextureGutter;

    bool IsValid() const
    {
        if (!(WorldMax.x > WorldMin.x) || !(WorldMax.y > WorldMin.y) || !(WorldMax.z > WorldMin.z))
            return false;
        if (PageCountX == 0u || PageCountX > 64u || PageCountY == 0u || PageCountY > 64u ||
            PhysicalPages == 0u || PhysicalPages > 256u || FramesInFlight == 0u)
            return false;
        if (PageSize != kRuntimeVirtualTexturePageSize || Gutter != kRuntimeVirtualTextureGutter)
            return false;
        if (MaxMipLevels == 0u || static_cast<uint32>(Projection) > 2u)
            return false;
        return true;
    }
};

struct RuntimeVirtualTexturePageKey
{
    uint32 Mip = 0u;
    uint32 X = 0u;
    uint32 Y = 0u;

    bool operator==(const RuntimeVirtualTexturePageKey&) const = default;
};

struct RuntimeVirtualTexturePageRequest
{
    RuntimeVirtualTexturePageKey Key{};
    uint32 PhysicalLayer = 0u;
    uint64 Generation = 0u;
};

enum class RuntimeVirtualTextureWeightSource : int32
{
    Constant = -1,
    SplatRed = 0,
    SplatGreen = 1,
    SplatBlue = 2,
    SplatAlpha = 3,
};

struct RuntimeVirtualTextureLayerConfig
{
    float Tiling = 1.0f;
    float Weight = 1.0f;
    RuntimeVirtualTextureWeightSource WeightSource = RuntimeVirtualTextureWeightSource::Constant;
};

// Push-constant block of `runtime_virtual_texture_project.comp`. Its layout is two uvec4,
// two vec4, and a vec4[4], 128 bytes total.
struct RuntimeVirtualTextureProjectionPushConstants
{
    uint32 PageInfo[4] = {0u, 0u, 0u, 0u}; // mip, pageX, pageY, physicalLayer
    uint32 MipInfo[4] = {0u, 0u, 0u, 0u};  // mipWidth, mipHeight, physicalSize, projectionAxis
    Mathematics::Vector4 WorldOrigin{};
    Mathematics::Vector4 WorldExtent{};
    Mathematics::Vector4 LayerConfig[kRuntimeVirtualTextureMaxLayers]{};
};
static_assert(sizeof(RuntimeVirtualTextureProjectionPushConstants) == 128u);

} // namespace GameEngine::Engine::Renderer
