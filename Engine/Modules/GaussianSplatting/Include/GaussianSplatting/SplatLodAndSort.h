#pragma once

#include "GaussianSplatting/SplatCloud.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <vector>

namespace GameEngine::GaussianSplatting
{

struct SplatLodChain
{
    // Level 0 = original finest detail; each coarser level spatial-clusters and merges Gaussians.
    std::vector<SplatCloud> Levels;
};

struct ProjectedSplat2D
{
    uint32 SourceIndex = 0;
    float32 DepthNdcReverseZ = 0.0f; // Reverse-Z: smaller = farther, larger = closer
    float32 ViewDepth = 0.0f;
    Mathematics::Vector2 CenterPx{0.0f, 0.0f};
    Mathematics::Vector3 ConicInvCov2D{1.0f, 0.0f, 1.0f}; // (a, b, c) symmetric inverse 2D covariance
    float32 RadiusPx = 0.0f;
    float32 Opacity = 0.0f;
    Mathematics::Vector3 Color{0.0f, 0.0f, 0.0f};
};

/// Builds a hierarchical spatial-clustered SplatLod chain from `base`.
SplatLodChain BuildSplatLodChain(const SplatCloud& base,
                                 uint32 maxLevels = 4u,
                                 float32 baseCellSizeMeters = 0.1f);

/// Projects visible Gaussians to 2D ellipses and sorts back-to-front (ascending reverse-Z NDC depth).
std::vector<ProjectedSplat2D> SortSplatsBackToFront(const SplatCloud& cloud,
                                                    const Mathematics::Vector3& cameraPos,
                                                    const Mathematics::Matrix4x4& viewMatrix,
                                                    const Mathematics::Matrix4x4& projMatrix,
                                                    uint32 viewportWidth,
                                                    uint32 viewportHeight,
                                                    float32 nearZ);

} // namespace GameEngine::GaussianSplatting
