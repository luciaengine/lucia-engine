#pragma once

#include "Assets/ModelAsset.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Types/Types.h"

#include <cstdint>
#include <span>

namespace GameEngine
{

inline constexpr uint32 kClusterLODVoxelFlagValid = 0x01000000u;

/// Compact 32-byte 4x4x4 sparse occupancy brick for sub-pixel / distant foliage clusters.
/// Matches `ClusterLODVoxelBrickGPU` in `cluster_lod_vis_common.glsl` (std430).
struct alignas(16) ClusterLODVoxelBrickGPU
{
    Mathematics::Vector4 AabbMinAndVoxelSizeX{0.0f, 0.0f, 0.0f, 0.0f}; // xyz = brick min, w = voxel size X
    uint32 OccupancyLo = 0u;       // bits 0..31  (voxel index = x + y*4 + z*16)
    uint32 OccupancyHi = 0u;       // bits 32..63 (voxel index = x + y*4 + z*16)
    uint32 VoxelSizeYZPacked = 0u; // IEEE-754 half2: low 16 = size Y, high 16 = size Z
    uint32 FlagsAndAlpha = 0u;     // bits 0..7 = mean coverage [0..255], bits 8..23 = materialIndex, bit 24 = valid
};
static_assert(sizeof(ClusterLODVoxelBrickGPU) == 32u, "ClusterLODVoxelBrickGPU must match std430");

struct AlphaCutoutRect
{
    float UMin = 0.0f;
    float VMin = 0.0f;
    float UMax = 1.0f;
    float VMax = 1.0f;
    float AreaSavedRatio = 0.0f;
    bool FoundOpaque = false;
};

/// Scans an RGBA8 cutout texture and returns the tight UV bounding rectangle covering texels
/// with alpha >= `alphaCutoff`, expanded by `guardTexels` pixels on each edge.
AlphaCutoutRect ComputeTightAlphaRect(std::span<const uint8> rgba8Pixels,
                                      uint32 width,
                                      uint32 height,
                                      float alphaCutoff,
                                      uint32 guardTexels = 1u);

/// Clips a 4-vertex planar quad card's vertex positions and UVs proportionally onto `rect`,
/// removing wasted transparent border area without adding vertices.
bool TrimAlphaCutoutQuadPositionsAndUvs(std::span<Vertex> quadVertices, const AlphaCutoutRect& rect);

/// Builds a 4x4x4 sparse occupancy brick from a cluster's triangles inside `[aabbMin, aabbMax]`.
/// When `rgba8Pixels` is non-empty, samples the texture alpha channel against `alphaCutoff`
/// so transparent card regions stay empty in the brick.
ClusterLODVoxelBrickGPU BuildClusterLODVoxelBrick(std::span<const Vertex> vertices,
                                                  std::span<const uint32> indices,
                                                  const Mathematics::Vector3& aabbMin,
                                                  const Mathematics::Vector3& aabbMax,
                                                  std::span<const uint8> rgba8Pixels,
                                                  uint32 texWidth,
                                                  uint32 texHeight,
                                                  float alphaCutoff,
                                                  uint32 materialIndex = 0u);

/// Counts occupied voxels in a brick's 64-bit occupancy mask.
uint32 CountOccupiedVoxels(const ClusterLODVoxelBrickGPU& brick);

} // namespace GameEngine
