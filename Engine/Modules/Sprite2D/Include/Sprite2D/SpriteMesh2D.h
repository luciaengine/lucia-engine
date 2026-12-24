#pragma once

#include "Mathematics/Vector2.h"
#include "Sprite2D/Skeleton2D.h"
#include "Types/Types.h"

#include <span>
#include <vector>

namespace GameEngine::Sprite2D
{

struct SpriteMeshVertex2D
{
    Mathematics::Vector2 RestPosition{0.0f, 0.0f};
    Mathematics::Vector2 UV{0.0f, 0.0f};
    uint16 BoneIndices[4]{0, 0, 0, 0};
    float32 BoneWeights[4]{1.0f, 0.0f, 0.0f, 0.0f};
};

struct SpriteMesh2D
{
    std::vector<SpriteMeshVertex2D> Vertices;
    std::vector<uint32> Indices;
};

/**
 * @brief Builds a triangulated 2D grid mesh for a sprite quad. When `rgbaOpt`
 * is provided, cells whose covered pixels are all below `alphaThreshold` are
 * culled so transparent margins carry no geometry.
 */
SpriteMesh2D BuildSpriteMeshGrid2D(uint32 cols,
                                   uint32 rows,
                                   float32 width,
                                   float32 height,
                                   const Mathematics::Vector2& pivot = {0.5f, 0.5f},
                                   const uint8* rgbaOpt = nullptr,
                                   uint32 imgW = 0,
                                   uint32 imgH = 0,
                                   uint8 alphaThreshold = 1);

/**
 * @brief Automatically binds up to 4 normalized bone weights per vertex using
 * inverse-distance falloff to each bone segment (origin -> tip).
 */
void BindSpriteMeshWeights2D(SpriteMesh2D& mesh,
                             const Skeleton2D& restSkeleton,
                             float32 falloffPower = 2.0f);

/** Linear-blend 2D skinning from bind poses to current world poses. */
void SkinSpriteMesh2D(const SpriteMesh2D& mesh,
                      std::span<const BoneWorldPose2D> bindPoses,
                      std::span<const BoneWorldPose2D> currentPoses,
                      std::vector<Mathematics::Vector2>& outPositions);

} // namespace GameEngine::Sprite2D
