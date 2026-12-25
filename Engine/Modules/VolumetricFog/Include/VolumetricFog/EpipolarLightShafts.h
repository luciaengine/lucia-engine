#pragma once

// Clean-room epipolar light shaft solver implementing screen-space epipolar slice
// construction, per-slice 1D min/max shadow-depth skip pyramids, hierarchical
// shadow raymarching, and depth-aware bilateral upsampling.
// Design reference: https://blueprintbin.com/epipolar-light-shafts (MIT, clean-room).

#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"

#include <cstdint>
#include <vector>

namespace GameEngine::VolumetricFog
{

struct EpipolarLightShaftConfig
{
    uint32_t sliceCount = 256;
    uint32_t maxSamplesPerSlice = 256;
    uint32_t screenWidth = 1280;
    uint32_t screenHeight = 720;

    float maxRayDistance = 200.0f;
    float extinction = 0.04f;
    float scatteringStrength = 1.0f;
    float anisotropy = 0.72f;

    float shadowBias = 0.002f;
    float depthBreakThreshold = 0.05f;
    float bilateralSigmaDepth = 0.04f;

    uint32_t skipTreeMinLevel = 1;
    bool enableMinMaxSkipTree = true;

    Mathematics::Vector3 lightColor{1.0f, 0.92f, 0.78f};
    Mathematics::Vector3 lightDirection{0.3f, 0.6f, 0.74f};
    float lightIntensity = 1.0f;
};

struct EpipolarLightProjection
{
    Mathematics::Vector2 lightUv{0.5f, 0.5f};
    float clipW = 1.0f;
    float behindSign = 1.0f;
    bool lightInFront = true;
    bool lightOnScreen = true;
    bool valid = false;
};

struct EpipolarSlice
{
    Mathematics::Vector2 startUv{0.0f, 0.0f};
    Mathematics::Vector2 endUv{1.0f, 0.0f};
    Mathematics::Vector2 direction{1.0f, 0.0f};
    float length = 0.0f;
    float perimeterT = 0.0f;
    bool valid = false;
};

// Node in a per-slice 1D hierarchical min/max skip tree.
// Stores conservative bounds for both the shadow-map depth and the ray sample
// depth across the node's span so uniform lit/shadowed intervals skip in O(1)
// even when light-space depth is non-monotonic along a slice.
struct MinMaxDepthNode
{
    float minShadowDepth = 1.0f;
    float maxShadowDepth = 1.0f;
    float minRayDepth = 0.0f;
    float maxRayDepth = 0.0f;
};

// Flat power-of-two binary pyramid for a single epipolar slice.
// Level 0 stores leaf samples; level (levelCount - 1) is the single root node.
struct MinMaxShadowTree
{
    uint32_t leafCount = 0;
    uint32_t levelCount = 0;
    std::vector<uint32_t> levelOffsets;
    std::vector<uint32_t> levelSizes;
    std::vector<MinMaxDepthNode> nodes;

    [[nodiscard]] const MinMaxDepthNode& GetNode(uint32_t level, uint32_t index) const;
    [[nodiscard]] uint32_t GetNodeSpan(uint32_t level) const;
};

struct EpipolarSliceSampleInput
{
    // Light-space depth of the raymarch sample point (same units as shadowDepth).
    // Sample is lit when rayDepth <= shadowDepth + shadowBias.
    float rayDepth = 0.0f;
    // Depth fetched from the shadow map at this sample's light-space projection.
    float shadowDepth = 1.0f;
};

struct EpipolarSampleResult
{
    Mathematics::Vector3 inScattering{0.0f, 0.0f, 0.0f};
    float sceneDepth = 1.0f;
    float transmittance = 1.0f;
    bool valid = false;
};

struct EpipolarRaymarchStats
{
    uint32_t leafEvaluations = 0;
    uint32_t nodesVisited = 0;
    uint32_t spansSkippedLit = 0;
    uint32_t spansSkippedShadowed = 0;
    uint32_t samplesSkipped = 0;
};

struct EpipolarRaymarchResult
{
    Mathematics::Vector3 inScattering{0.0f, 0.0f, 0.0f};
    float transmittance = 1.0f;
    EpipolarRaymarchStats stats{};
};

struct EpipolarScreenBuffer
{
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<Mathematics::Vector3> pixels;
};

// Sanitized effective configuration (clamped dimensions and valid numerical bounds).
[[nodiscard]] EpipolarLightShaftConfig SanitizeConfig(const EpipolarLightShaftConfig& config);

// Evaluates normalized Henyey-Greenstein scattering phase function.
[[nodiscard]] float EvaluateHenyeyGreenstein(float cosTheta, float anisotropy);

// Projects a directional light vector (pointing toward the light) into screen UV space.
[[nodiscard]] EpipolarLightProjection ProjectDirectionalLightToScreen(
    const Mathematics::Vector3& directionTowardLight,
    const Mathematics::Matrix4x4& viewProjection);

// Projects a world-space positional light into screen UV space.
[[nodiscard]] EpipolarLightProjection ProjectLightPositionToScreen(
    const Mathematics::Vector3& worldPosition,
    const Mathematics::Matrix4x4& viewProjection);

// Returns a point on the unit viewport perimeter [0,1]^2 for perimeterT in [0, 4).
[[nodiscard]] Mathematics::Vector2 ViewportPerimeterPoint(float perimeterT);

// Maps a viewport border point back onto perimeter coordinate [0, 4).
[[nodiscard]] float ViewportPointToPerimeter(const Mathematics::Vector2& borderUv);

// Builds epipolar slice segments fanning from the light across all four viewport borders.
[[nodiscard]] std::vector<EpipolarSlice> BuildEpipolarSlices(
    const EpipolarLightProjection& projection,
    const EpipolarLightShaftConfig& config);

// Inverse mapping from screen UV into continuous (sliceCoord, sampleCoord) coordinates.
// Returns false when no valid slice covers the pixel.
[[nodiscard]] bool MapUvToEpipolarSlice(
    const Mathematics::Vector2& uv,
    const EpipolarLightProjection& projection,
    const std::vector<EpipolarSlice>& slices,
    float& outSliceCoord,
    float& outSampleCoord);

// Builds a power-of-two 1D min/max shadow-depth pyramid for one epipolar slice.
[[nodiscard]] MinMaxShadowTree BuildMinMaxShadowTree(
    const std::vector<EpipolarSliceSampleInput>& samples);

// Brute-force reference raymarch across a slice's samples (matches closed-form
// uniform-step Beer-Lambert accumulation used by the skip tree).
[[nodiscard]] EpipolarRaymarchResult RaymarchSliceBruteForce(
    const std::vector<EpipolarSliceSampleInput>& samples,
    float rayLength,
    float phaseValue,
    const EpipolarLightShaftConfig& config);

// Hierarchical skip-tree raymarch across a slice's samples using the 1D min/max tree.
// Skips uniformly lit or uniformly shadowed power-of-two spans in O(1) with exact
// mathematical equivalence to brute-force marching.
[[nodiscard]] EpipolarRaymarchResult RaymarchSliceWithSkipTree(
    const std::vector<EpipolarSliceSampleInput>& samples,
    const MinMaxShadowTree& tree,
    float rayLength,
    float phaseValue,
    const EpipolarLightShaftConfig& config);

// Evaluates depth-aware bilateral upsampling at a single screen UV from epipolar samples.
// epipolarSamples is laid out row-major: [sliceIndex * samplesPerSlice + sampleIndex].
[[nodiscard]] Mathematics::Vector3 UpsampleEpipolarPixel(
    const Mathematics::Vector2& uv,
    float sceneDepth,
    const EpipolarLightProjection& projection,
    const std::vector<EpipolarSlice>& slices,
    uint32_t samplesPerSlice,
    const std::vector<EpipolarSampleResult>& epipolarSamples,
    const EpipolarLightShaftConfig& config);

// Upsamples an entire epipolar buffer back onto a screen-resolution image using sceneDepthBuffer.
[[nodiscard]] EpipolarScreenBuffer UpsampleEpipolarToScreen(
    uint32_t screenWidth,
    uint32_t screenHeight,
    const std::vector<float>& sceneDepthBuffer,
    const EpipolarLightProjection& projection,
    const std::vector<EpipolarSlice>& slices,
    uint32_t samplesPerSlice,
    const std::vector<EpipolarSampleResult>& epipolarSamples,
    const EpipolarLightShaftConfig& config);

} // namespace GameEngine::VolumetricFog
