#include "VolumetricFog/EpipolarLightShafts.h"

#include "Mathematics/Vector4.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace GameEngine::VolumetricFog
{
namespace
{

constexpr float kPi = 3.14159265358979323846f;
constexpr float kEpsilon = 1.0e-6f;
constexpr float kFarProjectionScale = 100.0f;

float ClampFinite(float value, float minValue, float maxValue, float fallback)
{
    if (!std::isfinite(value))
        return fallback;
    return std::clamp(value, minValue, maxValue);
}

Mathematics::Vector3 SanitizeRadiance(const Mathematics::Vector3& value)
{
    return Mathematics::Vector3(
        std::isfinite(value.x) ? std::max(value.x, 0.0f) : 0.0f,
        std::isfinite(value.y) ? std::max(value.y, 0.0f) : 0.0f,
        std::isfinite(value.z) ? std::max(value.z, 0.0f) : 0.0f);
}

uint32_t NextPowerOfTwo(uint32_t value)
{
    if (value <= 1u)
        return 1u;
    uint32_t p = 1u;
    while (p < value && p < (1u << 30u))
        p <<= 1u;
    return p;
}

float WrapPerimeter(float perimeterT)
{
    if (!std::isfinite(perimeterT))
        return 0.0f;
    float wrapped = std::fmod(perimeterT, 4.0f);
    if (wrapped < 0.0f)
        wrapped += 4.0f;
    if (wrapped >= 4.0f)
        wrapped = 0.0f;
    return wrapped;
}

bool IsInsideUnitViewport(const Mathematics::Vector2& uv)
{
    return uv.x >= 0.0f && uv.x <= 1.0f && uv.y >= 0.0f && uv.y <= 1.0f;
}

// Liang-Barsky intersection of ray P(t) = origin + dir * t with [0, 1]^2.
bool IntersectRayWithUnitViewport(
    const Mathematics::Vector2& origin,
    const Mathematics::Vector2& dir,
    float& outEnterT,
    float& outExitT)
{
    float tMin = -std::numeric_limits<float>::infinity();
    float tMax = std::numeric_limits<float>::infinity();

    auto clipAxis = [&](float p0, float d) -> bool
    {
        if (std::abs(d) <= 1.0e-8f)
            return p0 >= 0.0f && p0 <= 1.0f;
        const float invD = 1.0f / d;
        float t0 = (0.0f - p0) * invD;
        float t1 = (1.0f - p0) * invD;
        if (t0 > t1)
            std::swap(t0, t1);
        tMin = std::max(tMin, t0);
        tMax = std::min(tMax, t1);
        return tMax >= tMin;
    };

    if (!clipAxis(origin.x, dir.x))
        return false;
    if (!clipAxis(origin.y, dir.y))
        return false;

    outEnterT = tMin;
    outExitT = tMax;
    return true;
}

// Intersects a ray starting from origin in direction dir with the boundary of [0, 1]^2,
// returning the farthest forward hit. Assumes dir is non-zero.
bool IntersectRayExitUnitViewport(
    const Mathematics::Vector2& origin,
    const Mathematics::Vector2& dir,
    Mathematics::Vector2& outExitUv)
{
    float tEnter = 0.0f;
    float tExit = 0.0f;
    if (!IntersectRayWithUnitViewport(origin, dir, tEnter, tExit))
        return false;
    if (tExit <= 1.0e-6f)
        return false;
    outExitUv = Mathematics::Vector2(
        std::clamp(origin.x + dir.x * tExit, 0.0f, 1.0f),
        std::clamp(origin.y + dir.y * tExit, 0.0f, 1.0f));
    return true;
}

EpipolarLightProjection FinalizeProjection(const Mathematics::Vector4& clip)
{
    EpipolarLightProjection result{};
    if (!std::isfinite(clip.x) || !std::isfinite(clip.y) || !std::isfinite(clip.w))
        return result;

    result.clipW = clip.w;
    result.lightInFront = clip.w >= 0.0f;
    result.behindSign = result.lightInFront ? 1.0f : -1.0f;

    if (std::abs(clip.w) > 1.0e-4f)
    {
        const float ndcX = clip.x / clip.w;
        const float ndcY = clip.y / clip.w;
        const float uvX = ndcX * 0.5f + 0.5f;
        const float uvY = ndcY * 0.5f + 0.5f;
        // Clamp extreme projections to keep slice rays numerically well-conditioned.
        const float dx = uvX - 0.5f;
        const float dy = uvY - 0.5f;
        const float dist = std::sqrt(dx * dx + dy * dy);
        if (dist > kFarProjectionScale)
        {
            const float inv = kFarProjectionScale / dist;
            result.lightUv = Mathematics::Vector2(0.5f + dx * inv, 0.5f + dy * inv);
        }
        else
        {
            result.lightUv = Mathematics::Vector2(uvX, uvY);
        }
    }
    else
    {
        const float len = std::sqrt(clip.x * clip.x + clip.y * clip.y);
        if (len <= kEpsilon)
            return result;
        const float dirX = clip.x / len;
        const float dirY = clip.y / len;
        result.lightUv = Mathematics::Vector2(
            0.5f + dirX * kFarProjectionScale,
            0.5f + dirY * kFarProjectionScale);
        result.lightInFront = true;
        result.behindSign = 1.0f;
    }

    result.lightOnScreen = IsInsideUnitViewport(result.lightUv);
    result.valid = std::isfinite(result.lightUv.x) && std::isfinite(result.lightUv.y);
    return result;
}

Mathematics::Vector3 ComputeBaseSourceRadiance(
    float phaseValue,
    const EpipolarLightShaftConfig& config)
{
    const float safePhase = std::isfinite(phaseValue) ? std::max(phaseValue, 0.0f) : 0.0f;
    const float scale = std::max(config.scatteringStrength, 0.0f)
        * std::max(config.lightIntensity, 0.0f)
        * safePhase;
    return SanitizeRadiance(config.lightColor * scale);
}

// Integrates a constant-visibility run of `spanCount` uniform steps in O(1) using the
// closed-form geometric series matching step-by-step Beer-Lambert accumulation.
void AccumulateUniformSpan(
    float visibility,
    uint32_t spanCount,
    float stepLength,
    float extinction,
    const Mathematics::Vector3& baseSource,
    float& ioTransmittance,
    Mathematics::Vector3& ioScattering)
{
    if (spanCount == 0u || ioTransmittance <= 0.0f)
        return;

    const float sigmaDs = std::max(extinction, 0.0f) * std::max(stepLength, 0.0f);
    const float stepTransmittance = std::exp(-sigmaDs);
    const float spanTransmittance = std::exp(-sigmaDs * static_cast<float>(spanCount));

    if (visibility > 0.0f)
    {
        float weightSum = 0.0f;
        if (sigmaDs < 1.0e-5f)
        {
            weightSum = stepLength * static_cast<float>(spanCount);
        }
        else
        {
            const float denom = 1.0f - stepTransmittance;
            weightSum = (denom > 1.0e-12f)
                ? stepLength * ((1.0f - spanTransmittance) / denom)
                : (stepLength * static_cast<float>(spanCount));
        }
        ioScattering = ioScattering + baseSource * (ioTransmittance * visibility * weightSum);
    }

    ioTransmittance *= spanTransmittance;
}

struct SkipTraversalContext
{
    const std::vector<EpipolarSliceSampleInput>& samples;
    const MinMaxShadowTree& tree;
    float stepLength;
    float extinction;
    float shadowBias;
    uint32_t minSkipLevel;
    Mathematics::Vector3 baseSource;
    float transmittance;
    Mathematics::Vector3 inScattering;
    EpipolarRaymarchStats stats;
};

void TraverseSkipTreeNode(
    SkipTraversalContext& ctx,
    uint32_t level,
    uint32_t nodeIndex,
    uint32_t sampleCount)
{
    const uint32_t span = ctx.tree.GetNodeSpan(level);
    const uint32_t rangeStart = nodeIndex * span;
    if (rangeStart >= sampleCount)
        return;

    const uint32_t rangeEnd = std::min(rangeStart + span, sampleCount);
    const uint32_t validCount = rangeEnd - rangeStart;
    ++ctx.stats.nodesVisited;

    const MinMaxDepthNode& node = ctx.tree.GetNode(level, nodeIndex);

    if (level >= ctx.minSkipLevel && validCount > 1u)
    {
        // Strictly all leaves satisfy rayDepth <= shadowDepth + bias.
        if (node.maxRayDepth <= node.minShadowDepth + ctx.shadowBias)
        {
            AccumulateUniformSpan(
                1.0f, validCount, ctx.stepLength, ctx.extinction,
                ctx.baseSource, ctx.transmittance, ctx.inScattering);
            ++ctx.stats.spansSkippedLit;
            ctx.stats.samplesSkipped += validCount;
            return;
        }
        // Strictly all leaves satisfy rayDepth > shadowDepth + bias.
        if (node.minRayDepth > node.maxShadowDepth + ctx.shadowBias)
        {
            AccumulateUniformSpan(
                0.0f, validCount, ctx.stepLength, ctx.extinction,
                ctx.baseSource, ctx.transmittance, ctx.inScattering);
            ++ctx.stats.spansSkippedShadowed;
            ctx.stats.samplesSkipped += validCount;
            return;
        }
    }

    if (level == 0u)
    {
        const EpipolarSliceSampleInput& s = ctx.samples[rangeStart];
        const float visibility = (s.rayDepth <= s.shadowDepth + ctx.shadowBias) ? 1.0f : 0.0f;
        AccumulateUniformSpan(
            visibility, 1u, ctx.stepLength, ctx.extinction,
            ctx.baseSource, ctx.transmittance, ctx.inScattering);
        ++ctx.stats.leafEvaluations;
        return;
    }

    const uint32_t childLevel = level - 1u;
    const uint32_t leftChild = nodeIndex * 2u;
    const uint32_t rightChild = leftChild + 1u;
    TraverseSkipTreeNode(ctx, childLevel, leftChild, sampleCount);
    TraverseSkipTreeNode(ctx, childLevel, rightChild, sampleCount);
}

int WrapSliceIndex(int idx, int count)
{
    if (count <= 0)
        return 0;
    int r = idx % count;
    if (r < 0)
        r += count;
    return r;
}

float ComputeDepthWeight(float candidateDepth, float referenceDepth, float threshold, float sigma)
{
    if (!std::isfinite(candidateDepth) || !std::isfinite(referenceDepth))
        return 0.0f;
    const float denom = std::max(std::abs(referenceDepth), 1.0e-4f);
    const float relDiff = std::abs(candidateDepth - referenceDepth) / denom;
    if (relDiff > threshold)
        return 0.0f;
    const float invSigma = 1.0f / std::max(sigma, 1.0e-4f);
    const float z = relDiff * invSigma;
    return std::exp(-0.5f * z * z);
}

} // namespace

const MinMaxDepthNode& MinMaxShadowTree::GetNode(uint32_t level, uint32_t index) const
{
    return nodes[levelOffsets[level] + index];
}

uint32_t MinMaxShadowTree::GetNodeSpan(uint32_t level) const
{
    return 1u << level;
}

EpipolarLightShaftConfig SanitizeConfig(const EpipolarLightShaftConfig& config)
{
    EpipolarLightShaftConfig out = config;
    out.sliceCount = std::clamp(out.sliceCount, 16u, 2048u);
    out.maxSamplesPerSlice = std::clamp(out.maxSamplesPerSlice, 16u, 1024u);
    out.screenWidth = std::max(out.screenWidth, 1u);
    out.screenHeight = std::max(out.screenHeight, 1u);
    out.maxRayDistance = ClampFinite(out.maxRayDistance, 0.1f, 10000.0f, 200.0f);
    out.extinction = ClampFinite(out.extinction, 0.0f, 10.0f, 0.04f);
    out.scatteringStrength = ClampFinite(out.scatteringStrength, 0.0f, 100.0f, 1.0f);
    out.anisotropy = ClampFinite(out.anisotropy, -0.95f, 0.95f, 0.72f);
    out.shadowBias = ClampFinite(out.shadowBias, 0.0f, 0.5f, 0.002f);
    out.depthBreakThreshold = ClampFinite(out.depthBreakThreshold, 1.0e-4f, 10.0f, 0.05f);
    out.bilateralSigmaDepth = ClampFinite(out.bilateralSigmaDepth, 1.0e-4f, 10.0f, 0.04f);
    out.lightIntensity = ClampFinite(out.lightIntensity, 0.0f, 1000.0f, 1.0f);
    out.lightColor = SanitizeRadiance(out.lightColor);
    return out;
}

float EvaluateHenyeyGreenstein(float cosTheta, float anisotropy)
{
    const float g = ClampFinite(anisotropy, -0.95f, 0.95f, 0.0f);
    const float mu = ClampFinite(cosTheta, -1.0f, 1.0f, 0.0f);
    const float g2 = g * g;
    const float denomBase = std::max(1.0f + g2 - 2.0f * g * mu, 1.0e-4f);
    const float denom = 4.0f * kPi * std::pow(denomBase, 1.5f);
    const float result = (1.0f - g2) / denom;
    return std::isfinite(result) ? std::max(result, 0.0f) : 0.0f;
}

EpipolarLightProjection ProjectDirectionalLightToScreen(
    const Mathematics::Vector3& directionTowardLight,
    const Mathematics::Matrix4x4& viewProjection)
{
    const Mathematics::Vector3 dir = directionTowardLight.NormalizeOrZero();
    if (dir.LengthSquared() <= kEpsilon)
        return EpipolarLightProjection{};

    const glm::vec4 clipGlm = viewProjection.GetGLM() * glm::vec4(dir.x, dir.y, dir.z, 0.0f);
    return FinalizeProjection(Mathematics::Vector4(clipGlm));
}

EpipolarLightProjection ProjectLightPositionToScreen(
    const Mathematics::Vector3& worldPosition,
    const Mathematics::Matrix4x4& viewProjection)
{
    const glm::vec4 clipGlm = viewProjection.GetGLM() * glm::vec4(worldPosition.x, worldPosition.y, worldPosition.z, 1.0f);
    return FinalizeProjection(Mathematics::Vector4(clipGlm));
}

Mathematics::Vector2 ViewportPerimeterPoint(float perimeterT)
{
    const float t = WrapPerimeter(perimeterT);
    if (t < 1.0f)
        return Mathematics::Vector2(t, 0.0f);
    if (t < 2.0f)
        return Mathematics::Vector2(1.0f, t - 1.0f);
    if (t < 3.0f)
        return Mathematics::Vector2(3.0f - t, 1.0f);
    return Mathematics::Vector2(0.0f, 4.0f - t);
}

float ViewportPointToPerimeter(const Mathematics::Vector2& borderUv)
{
    const float x = std::clamp(borderUv.x, 0.0f, 1.0f);
    const float y = std::clamp(borderUv.y, 0.0f, 1.0f);

    const float dBottom = y;
    const float dRight = 1.0f - x;
    const float dTop = 1.0f - y;
    const float dLeft = x;

    float best = dBottom;
    float t = x;
    if (dRight < best)
    {
        best = dRight;
        t = 1.0f + y;
    }
    if (dTop < best)
    {
        best = dTop;
        t = 2.0f + (1.0f - x);
    }
    if (dLeft < best)
    {
        t = 3.0f + (1.0f - y);
    }
    return WrapPerimeter(t);
}

std::vector<EpipolarSlice> BuildEpipolarSlices(
    const EpipolarLightProjection& projection,
    const EpipolarLightShaftConfig& config)
{
    const EpipolarLightShaftConfig safeCfg = SanitizeConfig(config);
    std::vector<EpipolarSlice> slices(safeCfg.sliceCount);
    if (!projection.valid)
        return slices;

    const float invCount = 1.0f / static_cast<float>(safeCfg.sliceCount);
    for (uint32_t i = 0; i < safeCfg.sliceCount; ++i)
    {
        EpipolarSlice slice{};
        slice.perimeterT = (static_cast<float>(i) + 0.5f) * invCount * 4.0f;
        const Mathematics::Vector2 borderUv = ViewportPerimeterPoint(slice.perimeterT);

        if (projection.lightOnScreen)
        {
            const Mathematics::Vector2 delta = borderUv - projection.lightUv;
            const float len = delta.Length();
            slice.startUv = projection.lightUv;
            slice.endUv = borderUv;
            slice.length = len;
            slice.direction = (len > kEpsilon) ? (delta / len) : Mathematics::Vector2(1.0f, 0.0f);
            slice.valid = true;
        }
        else
        {
            const Mathematics::Vector2 rawDir = (borderUv - projection.lightUv) * projection.behindSign;
            const float rawLen = rawDir.Length();
            if (rawLen <= kEpsilon)
                continue;

            const Mathematics::Vector2 unitDir = rawDir / rawLen;
            float tEnter = 0.0f;
            float tExit = 0.0f;
            if (!IntersectRayWithUnitViewport(projection.lightUv, unitDir, tEnter, tExit))
                continue;

            const float clampedEnter = std::max(tEnter, 0.0f);
            if (tExit <= clampedEnter + kEpsilon)
                continue;

            slice.startUv = Mathematics::Vector2(
                std::clamp(projection.lightUv.x + unitDir.x * clampedEnter, 0.0f, 1.0f),
                std::clamp(projection.lightUv.y + unitDir.y * clampedEnter, 0.0f, 1.0f));
            slice.endUv = Mathematics::Vector2(
                std::clamp(projection.lightUv.x + unitDir.x * tExit, 0.0f, 1.0f),
                std::clamp(projection.lightUv.y + unitDir.y * tExit, 0.0f, 1.0f));
            const Mathematics::Vector2 clippedDelta = slice.endUv - slice.startUv;
            slice.length = clippedDelta.Length();
            if (slice.length > kEpsilon)
            {
                slice.direction = clippedDelta / slice.length;
                slice.valid = true;
            }
        }

        slices[i] = slice;
    }

    return slices;
}

bool MapUvToEpipolarSlice(
    const Mathematics::Vector2& uv,
    const EpipolarLightProjection& projection,
    const std::vector<EpipolarSlice>& slices,
    float& outSliceCoord,
    float& outSampleCoord)
{
    outSliceCoord = 0.0f;
    outSampleCoord = 0.0f;

    if (!projection.valid || slices.empty())
        return false;
    if (!std::isfinite(uv.x) || !std::isfinite(uv.y))
        return false;

    const Mathematics::Vector2 clampedUv(std::clamp(uv.x, 0.0f, 1.0f), std::clamp(uv.y, 0.0f, 1.0f));
    const Mathematics::Vector2 delta = clampedUv - projection.lightUv;
    const float dist = delta.Length();

    // Pixel sitting directly on the light source projects cleanly to sample 0 of slice 0.
    if (dist <= kEpsilon)
    {
        outSliceCoord = 0.0f;
        outSampleCoord = 0.0f;
        return true;
    }

    const Mathematics::Vector2 rayDir = (delta / dist) * projection.behindSign;
    Mathematics::Vector2 borderUv{};
    if (!IntersectRayExitUnitViewport(projection.lightUv, rayDir, borderUv))
    {
        borderUv = clampedUv;
    }

    const float perimeterT = ViewportPointToPerimeter(borderUv);
    const float sliceCountF = static_cast<float>(slices.size());
    outSliceCoord = perimeterT * 0.25f * sliceCountF - 0.5f;

    const int nearestSliceIdx = WrapSliceIndex(
        static_cast<int>(std::floor(outSliceCoord + 0.5f)),
        static_cast<int>(slices.size()));
    const EpipolarSlice& slice = slices[static_cast<size_t>(nearestSliceIdx)];
    if (!slice.valid || slice.length <= kEpsilon)
    {
        outSampleCoord = 0.0f;
        return false;
    }

    const float along = Mathematics::Vector2::Dot(clampedUv - slice.startUv, slice.direction);
    outSampleCoord = std::clamp(along / slice.length, 0.0f, 1.0f);
    return true;
}

MinMaxShadowTree BuildMinMaxShadowTree(const std::vector<EpipolarSliceSampleInput>& samples)
{
    MinMaxShadowTree tree{};
    if (samples.empty())
        return tree;

    const uint32_t sampleCount = static_cast<uint32_t>(samples.size());
    const uint32_t leafCount = NextPowerOfTwo(sampleCount);
    tree.leafCount = leafCount;

    uint32_t levelSize = leafCount;
    uint32_t totalNodes = 0u;
    while (true)
    {
        tree.levelOffsets.push_back(totalNodes);
        tree.levelSizes.push_back(levelSize);
        totalNodes += levelSize;
        if (levelSize == 1u)
            break;
        levelSize >>= 1u;
    }
    tree.levelCount = static_cast<uint32_t>(tree.levelSizes.size());
    tree.nodes.resize(totalNodes);

    // Populate level 0 leaves; pad out-of-range leaves with neutral bounds from last sample
    // so parent nodes remain valid (traversal clamps ranges to sampleCount).
    const EpipolarSliceSampleInput& lastValid = samples.back();
    for (uint32_t i = 0; i < leafCount; ++i)
    {
        const EpipolarSliceSampleInput& s = (i < sampleCount) ? samples[i] : lastValid;
        const float safeShadow = std::isfinite(s.shadowDepth) ? s.shadowDepth : 1.0f;
        const float safeRay = std::isfinite(s.rayDepth) ? s.rayDepth : 0.0f;
        tree.nodes[i] = MinMaxDepthNode{safeShadow, safeShadow, safeRay, safeRay};
    }

    // Bottom-up min/max reduction across levels.
    for (uint32_t level = 1u; level < tree.levelCount; ++level)
    {
        const uint32_t prevOffset = tree.levelOffsets[level - 1u];
        const uint32_t curOffset = tree.levelOffsets[level];
        const uint32_t curSize = tree.levelSizes[level];
        for (uint32_t j = 0; j < curSize; ++j)
        {
            const MinMaxDepthNode& a = tree.nodes[prevOffset + j * 2u];
            const MinMaxDepthNode& b = tree.nodes[prevOffset + j * 2u + 1u];
            tree.nodes[curOffset + j] = MinMaxDepthNode{
                std::min(a.minShadowDepth, b.minShadowDepth),
                std::max(a.maxShadowDepth, b.maxShadowDepth),
                std::min(a.minRayDepth, b.minRayDepth),
                std::max(a.maxRayDepth, b.maxRayDepth)
            };
        }
    }

    return tree;
}

EpipolarRaymarchResult RaymarchSliceBruteForce(
    const std::vector<EpipolarSliceSampleInput>& samples,
    float rayLength,
    float phaseValue,
    const EpipolarLightShaftConfig& config)
{
    EpipolarRaymarchResult result{};
    if (samples.empty() || !std::isfinite(rayLength) || rayLength <= 0.0f)
        return result;

    const EpipolarLightShaftConfig safeCfg = SanitizeConfig(config);
    const float clampedLen = std::min(rayLength, safeCfg.maxRayDistance);
    const float stepLength = clampedLen / static_cast<float>(samples.size());
    const Mathematics::Vector3 baseSource = ComputeBaseSourceRadiance(phaseValue, safeCfg);

    float transmittance = 1.0f;
    Mathematics::Vector3 inScattering(0.0f, 0.0f, 0.0f);
    for (const EpipolarSliceSampleInput& s : samples)
    {
        const float safeRay = std::isfinite(s.rayDepth) ? s.rayDepth : 0.0f;
        const float safeShadow = std::isfinite(s.shadowDepth) ? s.shadowDepth : 1.0f;
        const float visibility = (safeRay <= safeShadow + safeCfg.shadowBias) ? 1.0f : 0.0f;
        AccumulateUniformSpan(
            visibility, 1u, stepLength, safeCfg.extinction,
            baseSource, transmittance, inScattering);
        ++result.stats.leafEvaluations;
    }

    result.inScattering = SanitizeRadiance(inScattering);
    result.transmittance = std::clamp(transmittance, 0.0f, 1.0f);
    return result;
}

EpipolarRaymarchResult RaymarchSliceWithSkipTree(
    const std::vector<EpipolarSliceSampleInput>& samples,
    const MinMaxShadowTree& tree,
    float rayLength,
    float phaseValue,
    const EpipolarLightShaftConfig& config)
{
    const EpipolarLightShaftConfig safeCfg = SanitizeConfig(config);
    if (!safeCfg.enableMinMaxSkipTree || tree.levelCount == 0u || tree.leafCount < samples.size())
    {
        return RaymarchSliceBruteForce(samples, rayLength, phaseValue, safeCfg);
    }

    EpipolarRaymarchResult result{};
    if (samples.empty() || !std::isfinite(rayLength) || rayLength <= 0.0f)
        return result;

    const float clampedLen = std::min(rayLength, safeCfg.maxRayDistance);
    const float stepLength = clampedLen / static_cast<float>(samples.size());

    SkipTraversalContext ctx{
        samples,
        tree,
        stepLength,
        safeCfg.extinction,
        safeCfg.shadowBias,
        std::min(safeCfg.skipTreeMinLevel, tree.levelCount - 1u),
        ComputeBaseSourceRadiance(phaseValue, safeCfg),
        1.0f,
        Mathematics::Vector3(0.0f, 0.0f, 0.0f),
        {}
    };

    TraverseSkipTreeNode(ctx, tree.levelCount - 1u, 0u, static_cast<uint32_t>(samples.size()));

    result.inScattering = SanitizeRadiance(ctx.inScattering);
    result.transmittance = std::clamp(ctx.transmittance, 0.0f, 1.0f);
    result.stats = ctx.stats;
    return result;
}

Mathematics::Vector3 UpsampleEpipolarPixel(
    const Mathematics::Vector2& uv,
    float sceneDepth,
    const EpipolarLightProjection& projection,
    const std::vector<EpipolarSlice>& slices,
    uint32_t samplesPerSlice,
    const std::vector<EpipolarSampleResult>& epipolarSamples,
    const EpipolarLightShaftConfig& config)
{
    const EpipolarLightShaftConfig safeCfg = SanitizeConfig(config);
    if (slices.empty() || samplesPerSlice == 0u || !std::isfinite(sceneDepth))
        return Mathematics::Vector3(0.0f, 0.0f, 0.0f);

    const size_t expectedCount = slices.size() * static_cast<size_t>(samplesPerSlice);
    if (epipolarSamples.size() < expectedCount)
        return Mathematics::Vector3(0.0f, 0.0f, 0.0f);

    float sliceCoord = 0.0f;
    float sampleCoord = 0.0f;
    if (!MapUvToEpipolarSlice(uv, projection, slices, sliceCoord, sampleCoord))
        return Mathematics::Vector3(0.0f, 0.0f, 0.0f);

    const int sliceCount = static_cast<int>(slices.size());
    const int sampleCount = static_cast<int>(samplesPerSlice);

    const float sFloorF = std::floor(sliceCoord);
    const int s0 = WrapSliceIndex(static_cast<int>(sFloorF), sliceCount);
    const int s1 = WrapSliceIndex(s0 + 1, sliceCount);
    const float sf = std::clamp(sliceCoord - sFloorF, 0.0f, 1.0f);

    const float scaledT = sampleCoord * static_cast<float>(std::max(sampleCount - 1, 0));
    const float tFloorF = std::floor(scaledT);
    const int t0 = std::clamp(static_cast<int>(tFloorF), 0, sampleCount - 1);
    const int t1 = std::clamp(t0 + 1, 0, sampleCount - 1);
    const float tf = std::clamp(scaledT - tFloorF, 0.0f, 1.0f);

    const int sIndices[2] = {s0, s1};
    const int tIndices[2] = {t0, t1};
    const float sWeights[2] = {1.0f - sf, sf};
    const float tWeights[2] = {1.0f - tf, tf};

    Mathematics::Vector3 accum(0.0f, 0.0f, 0.0f);
    float totalWeight = 0.0f;

    for (int si = 0; si < 2; ++si)
    {
        for (int ti = 0; ti < 2; ++ti)
        {
            const size_t idx = static_cast<size_t>(sIndices[si]) * samplesPerSlice + static_cast<size_t>(tIndices[ti]);
            const EpipolarSampleResult& sample = epipolarSamples[idx];
            if (!sample.valid)
                continue;
            const float depthW = ComputeDepthWeight(
                sample.sceneDepth, sceneDepth, safeCfg.depthBreakThreshold, safeCfg.bilateralSigmaDepth);
            const float w = sWeights[si] * tWeights[ti] * depthW;
            if (w > 0.0f)
            {
                accum = accum + SanitizeRadiance(sample.inScattering) * w;
                totalWeight += w;
            }
        }
    }

    if (totalWeight > 1.0e-6f)
        return SanitizeRadiance(accum / totalWeight);

    // Fallback across a small neighborhood around the discontinuity: prefer the closest
    // depth-matching valid sample rather than bleeding across foreground/background edges.
    Mathematics::Vector3 fallbackColor(0.0f, 0.0f, 0.0f);
    float bestDepthDiff = std::numeric_limits<float>::infinity();
    bool foundAny = false;
    const int baseS = WrapSliceIndex(static_cast<int>(std::floor(sliceCoord + 0.5f)), sliceCount);
    const int baseT = std::clamp(static_cast<int>(std::floor(scaledT + 0.5f)), 0, sampleCount - 1);

    for (int ds = -2; ds <= 2; ++ds)
    {
        const int s = WrapSliceIndex(baseS + ds, sliceCount);
        for (int dt = -2; dt <= 2; ++dt)
        {
            const int t = std::clamp(baseT + dt, 0, sampleCount - 1);
            const EpipolarSampleResult& sample = epipolarSamples[static_cast<size_t>(s) * samplesPerSlice + static_cast<size_t>(t)];
            if (!sample.valid || !std::isfinite(sample.sceneDepth))
                continue;
            const float diff = std::abs(sample.sceneDepth - sceneDepth);
            if (diff < bestDepthDiff)
            {
                bestDepthDiff = diff;
                fallbackColor = SanitizeRadiance(sample.inScattering);
                foundAny = true;
            }
        }
    }

    return foundAny ? fallbackColor : Mathematics::Vector3(0.0f, 0.0f, 0.0f);
}

EpipolarScreenBuffer UpsampleEpipolarToScreen(
    uint32_t screenWidth,
    uint32_t screenHeight,
    const std::vector<float>& sceneDepthBuffer,
    const EpipolarLightProjection& projection,
    const std::vector<EpipolarSlice>& slices,
    uint32_t samplesPerSlice,
    const std::vector<EpipolarSampleResult>& epipolarSamples,
    const EpipolarLightShaftConfig& config)
{
    EpipolarScreenBuffer output{};
    output.width = screenWidth;
    output.height = screenHeight;
    const size_t pixelCount = static_cast<size_t>(screenWidth) * static_cast<size_t>(screenHeight);
    output.pixels.resize(pixelCount);

    if (screenWidth == 0u || screenHeight == 0u || sceneDepthBuffer.size() < pixelCount)
        return output;

    const float invW = 1.0f / static_cast<float>(screenWidth);
    const float invH = 1.0f / static_cast<float>(screenHeight);

    for (uint32_t y = 0; y < screenHeight; ++y)
    {
        const float v = (static_cast<float>(y) + 0.5f) * invH;
        const size_t rowOffset = static_cast<size_t>(y) * static_cast<size_t>(screenWidth);
        for (uint32_t x = 0; x < screenWidth; ++x)
        {
            const float u = (static_cast<float>(x) + 0.5f) * invW;
            const size_t idx = rowOffset + x;
            output.pixels[idx] = UpsampleEpipolarPixel(
                Mathematics::Vector2(u, v),
                sceneDepthBuffer[idx],
                projection,
                slices,
                samplesPerSlice,
                epipolarSamples,
                config);
        }
    }

    return output;
}

} // namespace GameEngine::VolumetricFog
