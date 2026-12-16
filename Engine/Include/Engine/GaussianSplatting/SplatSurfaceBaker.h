#pragma once

#include "Assets/ModelAsset.h"
#include "GaussianSplatting/SplatCloud.h"
#include "Types/Types.h"

namespace GameEngine
{

struct SplatSurfaceBakeParams
{
    float32 VoxelSizeMeters = 0.1f;
    float32 IsoDensity = 0.25f;
    uint32 MaxGridDim = 96u;
    float32 BoundsPaddingMeters = 0.15f;
};

/// Splat-to-surface baker: splats Gaussian density onto Assets::VoxelGrid and extracts a watertight
/// triangle Mesh via ExtractMarchingCubesMesh for collision, shadow casting, or hardware RT proxy geometry.
Mesh BakeSplatSurfaceMesh(const GaussianSplatting::SplatCloud& cloud,
                          const SplatSurfaceBakeParams& params = {});

/// Compute the voxel grid dimensions that BakeSplatSurfaceMesh will allocate for `cloud`.
void ComputeSplatSurfaceGridDimensions(const GaussianSplatting::SplatCloud& cloud,
                                       const SplatSurfaceBakeParams& params,
                                       uint32& outDimX,
                                       uint32& outDimY,
                                       uint32& outDimZ);

} // namespace GameEngine
