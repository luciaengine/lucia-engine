#include "Engine/Rendering/RadianceCascades.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Engine::Renderer
{
namespace
{

constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kFourPi = 12.56637061435917295385f;
constexpr float kEpsilon = 1e-6f;

bool IsFinitePositive(float v)
{
    return std::isfinite(v) && v > 0.0f;
}

bool IsFiniteNonNegative(float v)
{
    return std::isfinite(v) && v >= 0.0f;
}

float SanitizeChannel(float v, float clampMax, uint32_t* outSanitizedCount)
{
    if (!std::isfinite(v))
    {
        if (outSanitizedCount != nullptr)
            ++(*outSanitizedCount);
        return 0.0f;
    }
    if (v < 0.0f)
        return 0.0f;
    if (clampMax > 0.0f && v > clampMax)
        return clampMax;
    return v;
}

uint32_t IntegerSqrtFloor(uint32_t value)
{
    uint32_t root = static_cast<uint32_t>(std::sqrt(static_cast<double>(value)));
    while ((root + 1u) * (root + 1u) <= value)
        ++root;
    while (root * root > value)
        --root;
    return root;
}

uint32_t PowU32Capped(uint32_t base, uint32_t exponent, uint32_t cap)
{
    uint64_t result = 1u;
    for (uint32_t i = 0u; i < exponent; ++i)
    {
        result *= static_cast<uint64_t>(base);
        if (result >= static_cast<uint64_t>(cap))
            return cap;
    }
    return static_cast<uint32_t>(result);
}

uint32_t HalvedGridExtent(uint32_t baseExtent, uint32_t cascadeIndex)
{
    uint32_t extent = std::max(1u, baseExtent);
    for (uint32_t c = 0u; c < cascadeIndex; ++c)
    {
        extent = (extent + 1u) / 2u;
        if (extent == 1u)
            break;
    }
    return std::max(1u, extent);
}

bool IntersectRayCircle(const Mathematics::Vector2& origin, const Mathematics::Vector2& dir,
                        const Mathematics::Vector2& center, float radius, float tMin, float tMax, float& outHitT)
{
    if (!(radius > 0.0f) || tMax <= tMin)
        return false;
    const Mathematics::Vector2 oc = origin - center;
    const float a = Mathematics::Vector2::Dot(dir, dir);
    if (!(a > kEpsilon))
        return false;
    const float halfB = Mathematics::Vector2::Dot(oc, dir);
    const float c = Mathematics::Vector2::Dot(oc, oc) - radius * radius;
    const float disc = halfB * halfB - a * c;
    if (disc < 0.0f)
        return false;
    const float sqrtDisc = std::sqrt(disc);
    const float t0 = (-halfB - sqrtDisc) / a;
    if (t0 >= tMin && t0 <= tMax)
    {
        outHitT = t0;
        return true;
    }
    const float t1 = (-halfB + sqrtDisc) / a;
    if (t1 >= tMin && t1 <= tMax)
    {
        outHitT = t1;
        return true;
    }
    return false;
}

bool IntersectRaySphere(const Mathematics::Vector3& origin, const Mathematics::Vector3& dir,
                        const Mathematics::Vector3& center, float radius, float tMin, float tMax, float& outHitT)
{
    if (!(radius > 0.0f) || tMax <= tMin)
        return false;
    const Mathematics::Vector3 oc = origin - center;
    const float a = Mathematics::Vector3::Dot(dir, dir);
    if (!(a > kEpsilon))
        return false;
    const float halfB = Mathematics::Vector3::Dot(oc, dir);
    const float c = Mathematics::Vector3::Dot(oc, oc) - radius * radius;
    const float disc = halfB * halfB - a * c;
    if (disc < 0.0f)
        return false;
    const float sqrtDisc = std::sqrt(disc);
    const float t0 = (-halfB - sqrtDisc) / a;
    if (t0 >= tMin && t0 <= tMax)
    {
        outHitT = t0;
        return true;
    }
    const float t1 = (-halfB + sqrtDisc) / a;
    if (t1 >= tMin && t1 <= tMax)
    {
        outHitT = t1;
        return true;
    }
    return false;
}

Mathematics::Vector3 SanitizeVec3(const Mathematics::Vector3& v, float clampMax, uint32_t* outSanitizedCount)
{
    return Mathematics::Vector3(SanitizeChannel(v.x, clampMax, outSanitizedCount),
                                SanitizeChannel(v.y, clampMax, outSanitizedCount),
                                SanitizeChannel(v.z, clampMax, outSanitizedCount));
}

RadianceIntervalSample FetchSample2D(const RadianceCascadeLevel2D& level, uint32_t x, uint32_t y, uint32_t rayIndex)
{
    const uint32_t cx = std::min(x, level.Interval.GridWidth - 1u);
    const uint32_t cy = std::min(y, level.Interval.GridHeight - 1u);
    const uint32_t cr = std::min(rayIndex, level.Interval.RayCount - 1u);
    const size_t idx = (static_cast<size_t>(cy) * level.Interval.GridWidth + cx) * level.Interval.RayCount + cr;
    return level.Samples[idx];
}

Mathematics::Vector2 ProbeWorldPos2D(const RadianceCascadeInterval& interval, uint32_t px, uint32_t py)
{
    return Mathematics::Vector2((static_cast<float>(px) + 0.5f) * interval.ProbeSpacing,
                                (static_cast<float>(py) + 0.5f) * interval.ProbeSpacing);
}

// Computes exact base-3D grid subdivision (Nphi_0, Nz_0) whose product equals baseRayCount.
void ResolveBase3DGrid(uint32_t baseRayCount, uint32_t& outPhi, uint32_t& outZ)
{
    const uint32_t safeBase = std::max(kRadianceCascadesMinBaseRays3D, baseRayCount);
    uint32_t bestZ = 2u;
    if (safeBase % 2u != 0u)
    {
        outPhi = safeBase;
        outZ = 1u;
        return;
    }
    const uint32_t maxZ = IntegerSqrtFloor(safeBase / 2u);
    for (uint32_t z = 2u; z <= maxZ; ++z)
    {
        if (safeBase % z == 0u && (safeBase / z) >= z)
            bestZ = z;
    }
    outZ = bestZ;
    outPhi = safeBase / bestZ;
}

} // namespace

uint32_t GetCascadeAngularBranching(RadianceCascadeDimension dimension)
{
    return (dimension == RadianceCascadeDimension::Dim3D) ? 8u : 4u;
}

bool ValidateRadianceCascadesConfig(const RadianceCascadesConfig& config, std::string* outError)
{
    auto fail = [&](const char* msg) -> bool
    {
        if (outError != nullptr)
            *outError = msg;
        return false;
    };

    if (config.CascadeCount == 0u || config.CascadeCount > kRadianceCascadesMaxLevels)
        return fail("CascadeCount must be in [1, 8].");
    if (config.GridWidth == 0u || config.GridHeight == 0u)
        return fail("GridWidth and GridHeight must be greater than zero.");
    if (config.Dimension == RadianceCascadeDimension::Dim3D && config.GridDepth == 0u)
        return fail("GridDepth must be greater than zero for 3D cascades.");
    if (!IsFinitePositive(config.BaseProbeSpacing))
        return fail("BaseProbeSpacing must be finite and positive.");
    if (!IsFinitePositive(config.BaseIntervalLength))
        return fail("BaseIntervalLength must be finite and positive.");
    if (!std::isfinite(config.IntervalBranching) || config.IntervalBranching <= 1.0f)
        return fail("IntervalBranching must be finite and strictly greater than 1.0.");
    if (!IsFiniteNonNegative(config.OverlapFraction))
        return fail("OverlapFraction must be finite and non-negative.");
    if (!IsFiniteNonNegative(config.RayBias))
        return fail("RayBias must be finite and non-negative.");
    if (!IsFinitePositive(config.RadianceClamp))
        return fail("RadianceClamp must be finite and positive.");

    const uint32_t minRays = (config.Dimension == RadianceCascadeDimension::Dim3D) ? kRadianceCascadesMinBaseRays3D
                                                                                    : kRadianceCascadesMinBaseRays2D;
    if (config.BaseRayCount < minRays)
        return fail("BaseRayCount is below the minimum required for the selected cascade dimension.");

    if (config.Dimension == RadianceCascadeDimension::Dim2D)
    {
        const uint32_t root = IntegerSqrtFloor(config.BaseRayCount);
        if (root * root != config.BaseRayCount)
            return fail("BaseRayCount for 2D cascades must be a perfect square (e.g. 4, 16).");
    }

    return true;
}

std::vector<RadianceCascadeInterval> BuildCascadeSchedule(const RadianceCascadesConfig& config)
{
    std::vector<RadianceCascadeInterval> schedule;
    const uint32_t count = std::clamp(config.CascadeCount, 1u, kRadianceCascadesMaxLevels);
    const float baseSpacing = IsFinitePositive(config.BaseProbeSpacing) ? config.BaseProbeSpacing : 1.0f;
    const float baseInterval = IsFinitePositive(config.BaseIntervalLength) ? config.BaseIntervalLength : 1.0f;
    const float branching =
        (std::isfinite(config.IntervalBranching) && config.IntervalBranching > 1.0f) ? config.IntervalBranching : 4.0f;
    const float overlap = IsFiniteNonNegative(config.OverlapFraction) ? config.OverlapFraction : 0.0f;
    const uint32_t angularBranch = GetCascadeAngularBranching(config.Dimension);
    const uint32_t minRays = (config.Dimension == RadianceCascadeDimension::Dim3D) ? kRadianceCascadesMinBaseRays3D
                                                                                    : kRadianceCascadesMinBaseRays2D;
    const uint32_t baseRays = std::max(minRays, config.BaseRayCount);
    const bool is3D = (config.Dimension == RadianceCascadeDimension::Dim3D);

    schedule.reserve(count);
    double cumulativeEnd = 0.0;
    double stepLength = static_cast<double>(baseInterval);
    double prevStepLength = 0.0;

    for (uint32_t c = 0u; c < count; ++c)
    {
        RadianceCascadeInterval item{};
        item.CascadeIndex = c;
        item.GridWidth = HalvedGridExtent(config.GridWidth, c);
        item.GridHeight = HalvedGridExtent(config.GridHeight, c);
        item.GridDepth = is3D ? HalvedGridExtent(config.GridDepth, c) : 1u;

        const uint32_t angularScale = PowU32Capped(angularBranch, c, 1u << 24u);
        const uint64_t rays = static_cast<uint64_t>(baseRays) * static_cast<uint64_t>(angularScale);
        item.RayCount = static_cast<uint32_t>(std::min<uint64_t>(rays, 1u << 24u));
        item.RaySide2D = is3D ? 0u : IntegerSqrtFloor(item.RayCount);

        item.ProbeSpacing = baseSpacing * static_cast<float>(1u << c);

        const double tStart = cumulativeEnd;
        const double tEnd = cumulativeEnd + stepLength;
        item.TStart = static_cast<float>(tStart);
        item.TEnd = static_cast<float>(tEnd);

        const double backOverlap = (c > 0u) ? (static_cast<double>(overlap) * prevStepLength) : 0.0;
        const double fwdOverlap = static_cast<double>(overlap) * stepLength;
        item.TraceTStart = static_cast<float>(std::max(0.0, tStart - backOverlap));
        item.TraceTEnd = static_cast<float>(tEnd + fwdOverlap);

        if (is3D)
        {
            item.SolidAngle = kFourPi / static_cast<float>(std::max(1u, item.RayCount));
            item.AngularStepRadians = std::sqrt(item.SolidAngle);
        }
        else
        {
            item.SolidAngle = kTwoPi / static_cast<float>(std::max(1u, item.RayCount));
            item.AngularStepRadians = item.SolidAngle;
        }

        schedule.push_back(item);
        prevStepLength = stepLength;
        cumulativeEnd = tEnd;
        stepLength *= static_cast<double>(branching);
    }

    return schedule;
}

bool ComputeCascadeAtlasDimensions2D(uint32_t screenWidth, uint32_t screenHeight, uint32_t cascadeCount,
                                     float baseProbeSpacing, uint32_t& outAtlasWidth, uint32_t& outAtlasHeight)
{
    if (screenWidth == 0u || screenHeight == 0u || cascadeCount == 0u || !IsFinitePositive(baseProbeSpacing))
    {
        outAtlasWidth = 0u;
        outAtlasHeight = 0u;
        return false;
    }

    const uint32_t clampedCascades = std::min(cascadeCount, kRadianceCascadesMaxLevels);
    const uint32_t maxRaySide = 2u << (clampedCascades - 1u);
    const uint32_t baseGridW = std::max(1u, static_cast<uint32_t>(std::ceil(static_cast<float>(screenWidth) / baseProbeSpacing)));
    const uint32_t baseGridH = std::max(1u, static_cast<uint32_t>(std::ceil(static_cast<float>(screenHeight) / baseProbeSpacing)));

    // Ensure the atlas is an exact multiple of the coarsest cascade's ray block so every cascade fits identically.
    const uint32_t blockW = (baseGridW * 2u + maxRaySide - 1u) / maxRaySide;
    const uint32_t blockH = (baseGridH * 2u + maxRaySide - 1u) / maxRaySide;
    outAtlasWidth = std::max(maxRaySide, blockW * maxRaySide);
    outAtlasHeight = std::max(maxRaySide, blockH * maxRaySide);
    return true;
}

RadianceCascadesParamsGPU BuildRadianceCascadesGpuParams(const RadianceCascadesConfig& config,
                                                         uint32_t screenWidth, uint32_t screenHeight,
                                                         const glm::mat4& viewProj, const glm::mat4& invViewProj,
                                                         const Mathematics::Vector3& cameraPos, bool useDepth,
                                                         uint32_t frameIndex)
{
    const auto schedule = BuildCascadeSchedule(config);
    const float maxDist = schedule.empty() ? 1.0f : schedule.back().TraceTEnd;

    RadianceCascadesParamsGPU params{};
    params.ViewProj = viewProj;
    params.InvViewProj = invViewProj;
    params.CameraPosAndBaseSpacing =
        glm::vec4(cameraPos.x, cameraPos.y, cameraPos.z, std::max(config.BaseProbeSpacing, kEpsilon));
    params.SkyRadianceAndMaxDist = glm::vec4(
        SanitizeChannel(config.SkyRadiance.x, config.RadianceClamp, nullptr),
        SanitizeChannel(config.SkyRadiance.y, config.RadianceClamp, nullptr),
        SanitizeChannel(config.SkyRadiance.z, config.RadianceClamp, nullptr),
        std::max(maxDist, kEpsilon));
    params.IntervalParams = glm::vec4(
        std::max(config.BaseIntervalLength, kEpsilon),
        std::max(config.IntervalBranching, 1.01f),
        std::max(config.OverlapFraction, 0.0f),
        std::max(config.RayBias, 0.0f));
    params.ScreenAndCascades = glm::uvec4(
        screenWidth, screenHeight, std::clamp(config.CascadeCount, 1u, kRadianceCascadesMaxLevels),
        std::max(config.BaseRayCount, kRadianceCascadesMinBaseRays2D));
    params.TraceFlags = glm::vec4(
        static_cast<float>(std::clamp(config.RaySteps, 1u, 64u)),
        std::max(config.DepthThickness, 0.01f),
        useDepth ? 1.0f : 0.0f,
        config.Dimension == RadianceCascadeDimension::Dim3D ? 1.0f : 0.0f);
    params.ColorParams = glm::vec4(
        std::max(config.RadianceClamp, 0.01f),
        std::max(config.GiIntensity, 0.0f),
        static_cast<float>(frameIndex),
        0.0f);
    return params;
}

RadianceCascadesPushConstantsGPU BuildCascadePushConstants(const RadianceCascadeInterval& current,
                                                           const RadianceCascadeInterval* upper,
                                                           uint32_t cascadeCount, uint32_t atlasWidth)
{
    RadianceCascadesPushConstantsGPU pc{};
    pc.CascadeIndex = current.CascadeIndex;
    pc.CascadeCount = cascadeCount;
    pc.ProbeGridX = current.GridWidth;
    pc.ProbeGridY = current.GridHeight;
    pc.RaysPerProbe = current.RayCount;
    if (upper != nullptr)
    {
        pc.UpperProbeGridX = upper->GridWidth;
        pc.UpperProbeGridY = upper->GridHeight;
        pc.UpperRaysPerProbe = upper->RayCount;
    }
    pc.TStart = current.TraceTStart;
    pc.TEnd = current.TraceTEnd;
    pc.ProbeSpacing = current.ProbeSpacing;
    pc.AtlasWidth = atlasWidth;
    return pc;
}

RadianceIntervalSample SanitizeRadianceInterval(const RadianceIntervalSample& sample, float radianceClamp,
                                                uint32_t* outSanitizedCount)
{
    RadianceIntervalSample out{};
    out.Radiance = SanitizeVec3(sample.Radiance, radianceClamp, outSanitizedCount);
    if (!std::isfinite(sample.Transmittance))
    {
        if (outSanitizedCount != nullptr)
            ++(*outSanitizedCount);
        out.Transmittance = 1.0f;
    }
    else
    {
        out.Transmittance = Math::Clamp01(sample.Transmittance);
    }
    return out;
}

RadianceIntervalSample MergeRadianceInterval(const RadianceIntervalSample& nearSample,
                                             const RadianceIntervalSample& farSample, float radianceClamp,
                                             uint32_t* outSanitizedCount)
{
    const RadianceIntervalSample safeNear = SanitizeRadianceInterval(nearSample, radianceClamp, outSanitizedCount);
    const RadianceIntervalSample safeFar = SanitizeRadianceInterval(farSample, radianceClamp, outSanitizedCount);

    RadianceIntervalSample merged{};
    merged.Radiance = safeNear.Radiance + safeNear.Transmittance * safeFar.Radiance;
    merged.Transmittance = safeNear.Transmittance * safeFar.Transmittance;
    return SanitizeRadianceInterval(merged, radianceClamp, outSanitizedCount);
}

Mathematics::Vector2 ComputeProbeDirection2D(uint32_t rayIndex, uint32_t rayCount)
{
    const uint32_t safeCount = std::max(1u, rayCount);
    const uint32_t idx = rayIndex % safeCount;
    const float angle = (static_cast<float>(idx) + 0.5f) / static_cast<float>(safeCount) * kTwoPi;
    return Mathematics::Vector2(std::cos(angle), std::sin(angle));
}

Mathematics::Vector3 ComputeProbeDirection3D(uint32_t rayIndex, uint32_t rayCount, uint32_t baseRayCount)
{
    uint32_t basePhi = 4u;
    uint32_t baseZ = 2u;
    ResolveBase3DGrid(baseRayCount, basePhi, baseZ);

    const uint32_t safeCount = std::max(basePhi * baseZ, rayCount);
    const uint32_t baseTotal = basePhi * baseZ;
    uint32_t ratio = std::max(1u, safeCount / baseTotal);
    uint32_t level = 0u;
    while (ratio >= 8u)
    {
        ratio /= 8u;
        ++level;
    }

    // Hierarchical base-8 decomposition: each level splits parent cell into 4 azimuth * 2 cos-theta children.
    uint32_t rem = rayIndex % safeCount;
    std::array<uint32_t, kRadianceCascadesMaxLevels> digits{};
    const uint32_t clampedLevel = std::min(level, kRadianceCascadesMaxLevels);
    for (uint32_t i = 0u; i < clampedLevel; ++i)
    {
        digits[clampedLevel - 1u - i] = rem % 8u;
        rem /= 8u;
    }

    uint32_t phiIdx = rem % basePhi;
    uint32_t zIdx = (rem / basePhi) % baseZ;
    uint32_t phiCount = basePhi;
    uint32_t zCount = baseZ;

    for (uint32_t i = 0u; i < clampedLevel; ++i)
    {
        const uint32_t digit = digits[i];
        const uint32_t phiChild = digit & 3u;
        const uint32_t zChild = (digit >> 2u) & 1u;
        phiIdx = phiIdx * 4u + phiChild;
        zIdx = zIdx * 2u + zChild;
        phiCount *= 4u;
        zCount *= 2u;
    }

    const float phi = (static_cast<float>(phiIdx) + 0.5f) / static_cast<float>(phiCount) * kTwoPi;
    const float cosTheta = 1.0f - 2.0f * (static_cast<float>(zIdx) + 0.5f) / static_cast<float>(zCount);
    const float clampedCos = std::clamp(cosTheta, -1.0f, 1.0f);
    const float sinTheta = std::sqrt(std::max(0.0f, 1.0f - clampedCos * clampedCos));
    return Mathematics::Vector3(sinTheta * std::cos(phi), clampedCos, sinTheta * std::sin(phi)).NormalizeOrZero();
}

BilinearProbeWeights2D ComputeBilinearWeights2D(const Mathematics::Vector2& localCoord, uint32_t gridWidth,
                                                uint32_t gridHeight)
{
    BilinearProbeWeights2D out{};
    const uint32_t maxX = (gridWidth > 0u) ? (gridWidth - 1u) : 0u;
    const uint32_t maxY = (gridHeight > 0u) ? (gridHeight - 1u) : 0u;

    const float cx = std::isfinite(localCoord.x) ? std::clamp(localCoord.x, 0.0f, static_cast<float>(maxX)) : 0.0f;
    const float cy = std::isfinite(localCoord.y) ? std::clamp(localCoord.y, 0.0f, static_cast<float>(maxY)) : 0.0f;

    const uint32_t x0 = static_cast<uint32_t>(std::floor(cx));
    const uint32_t y0 = static_cast<uint32_t>(std::floor(cy));
    const uint32_t x1 = std::min(x0 + 1u, maxX);
    const uint32_t y1 = std::min(y0 + 1u, maxY);

    const float fx = cx - static_cast<float>(x0);
    const float fy = cy - static_cast<float>(y0);

    out.ProbeX = {x0, x1, x0, x1};
    out.ProbeY = {y0, y0, y1, y1};
    out.Weights = {
        (1.0f - fx) * (1.0f - fy),
        fx * (1.0f - fy),
        (1.0f - fx) * fy,
        fx * fy,
    };
    return out;
}

TrilinearProbeWeights3D ComputeTrilinearWeights3D(const Mathematics::Vector3& localCoord, uint32_t gridWidth,
                                                  uint32_t gridHeight, uint32_t gridDepth)
{
    TrilinearProbeWeights3D out{};
    const uint32_t maxX = (gridWidth > 0u) ? (gridWidth - 1u) : 0u;
    const uint32_t maxY = (gridHeight > 0u) ? (gridHeight - 1u) : 0u;
    const uint32_t maxZ = (gridDepth > 0u) ? (gridDepth - 1u) : 0u;

    const float cx = std::isfinite(localCoord.x) ? std::clamp(localCoord.x, 0.0f, static_cast<float>(maxX)) : 0.0f;
    const float cy = std::isfinite(localCoord.y) ? std::clamp(localCoord.y, 0.0f, static_cast<float>(maxY)) : 0.0f;
    const float cz = std::isfinite(localCoord.z) ? std::clamp(localCoord.z, 0.0f, static_cast<float>(maxZ)) : 0.0f;

    const uint32_t x0 = static_cast<uint32_t>(std::floor(cx));
    const uint32_t y0 = static_cast<uint32_t>(std::floor(cy));
    const uint32_t z0 = static_cast<uint32_t>(std::floor(cz));
    const uint32_t x1 = std::min(x0 + 1u, maxX);
    const uint32_t y1 = std::min(y0 + 1u, maxY);
    const uint32_t z1 = std::min(z0 + 1u, maxZ);

    const float fx = cx - static_cast<float>(x0);
    const float fy = cy - static_cast<float>(y0);
    const float fz = cz - static_cast<float>(z0);

    size_t idx = 0u;
    for (uint32_t dz = 0u; dz < 2u; ++dz)
    {
        const uint32_t pz = (dz == 0u) ? z0 : z1;
        const float wz = (dz == 0u) ? (1.0f - fz) : fz;
        for (uint32_t dy = 0u; dy < 2u; ++dy)
        {
            const uint32_t py = (dy == 0u) ? y0 : y1;
            const float wy = (dy == 0u) ? (1.0f - fy) : fy;
            for (uint32_t dx = 0u; dx < 2u; ++dx)
            {
                const uint32_t px = (dx == 0u) ? x0 : x1;
                const float wx = (dx == 0u) ? (1.0f - fx) : fx;
                out.ProbeX[idx] = px;
                out.ProbeY[idx] = py;
                out.ProbeZ[idx] = pz;
                out.Weights[idx] = wx * wy * wz;
                ++idx;
            }
        }
    }
    return out;
}

RadianceIntervalSample TraceAnalyticInterval2D(const AnalyticScene2D& scene, const Mathematics::Vector2& origin,
                                               const Mathematics::Vector2& direction, float tStart, float tEnd,
                                               bool resolveSkyOnMiss, float radianceClamp)
{
    RadianceIntervalSample result{};
    const float safeStart = std::max(0.0f, tStart);
    const float safeEnd = std::max(safeStart, tEnd);

    struct HitRecord
    {
        float T = 0.0f;
        Mathematics::Vector3 Emission{};
        float Opacity = 1.0f;
    };

    std::vector<HitRecord> hits;
    hits.reserve(scene.Occluders.size());
    for (const auto& occluder : scene.Occluders)
    {
        float hitT = 0.0f;
        if (IntersectRayCircle(origin, direction, occluder.Center, occluder.Radius, safeStart, safeEnd, hitT))
        {
            hits.push_back(HitRecord{
                hitT,
                occluder.Emission,
                std::isfinite(occluder.Opacity) ? Math::Clamp01(occluder.Opacity) : 1.0f,
            });
        }
    }

    std::sort(hits.begin(), hits.end(), [](const HitRecord& a, const HitRecord& b) { return a.T < b.T; });

    for (const auto& hit : hits)
    {
        result.Radiance = result.Radiance + result.Transmittance * hit.Opacity * hit.Emission;
        result.Transmittance *= (1.0f - hit.Opacity);
        if (result.Transmittance <= 1e-4f)
        {
            result.Transmittance = 0.0f;
            break;
        }
    }

    if (resolveSkyOnMiss && result.Transmittance > 0.0f)
    {
        result.Radiance = result.Radiance + result.Transmittance * scene.SkyRadiance;
        result.Transmittance = 0.0f;
    }

    return SanitizeRadianceInterval(result, radianceClamp);
}

RadianceIntervalSample TraceAnalyticInterval3D(const AnalyticScene3D& scene, const Mathematics::Vector3& origin,
                                               const Mathematics::Vector3& direction, float tStart, float tEnd,
                                               bool resolveSkyOnMiss, float radianceClamp)
{
    RadianceIntervalSample result{};
    const float safeStart = std::max(0.0f, tStart);
    const float safeEnd = std::max(safeStart, tEnd);

    struct HitRecord
    {
        float T = 0.0f;
        Mathematics::Vector3 Emission{};
        float Opacity = 1.0f;
    };

    std::vector<HitRecord> hits;
    hits.reserve(scene.Occluders.size());
    for (const auto& occluder : scene.Occluders)
    {
        float hitT = 0.0f;
        if (IntersectRaySphere(origin, direction, occluder.Center, occluder.Radius, safeStart, safeEnd, hitT))
        {
            hits.push_back(HitRecord{
                hitT,
                occluder.Emission,
                std::isfinite(occluder.Opacity) ? Math::Clamp01(occluder.Opacity) : 1.0f,
            });
        }
    }

    std::sort(hits.begin(), hits.end(), [](const HitRecord& a, const HitRecord& b) { return a.T < b.T; });

    for (const auto& hit : hits)
    {
        result.Radiance = result.Radiance + result.Transmittance * hit.Opacity * hit.Emission;
        result.Transmittance *= (1.0f - hit.Opacity);
        if (result.Transmittance <= 1e-4f)
        {
            result.Transmittance = 0.0f;
            break;
        }
    }

    if (resolveSkyOnMiss && result.Transmittance > 0.0f)
    {
        result.Radiance = result.Radiance + result.Transmittance * scene.SkyRadiance;
        result.Transmittance = 0.0f;
    }

    return SanitizeRadianceInterval(result, radianceClamp);
}

RadianceCascadeGrid2D SolveRadianceCascades2D(const RadianceCascadesConfig& config, const AnalyticScene2D& scene,
                                              RadianceCascadesDiagnostics* outDiagnostics)
{
    RadianceCascadeGrid2D grid{};
    grid.Config = config;
    grid.Config.Dimension = RadianceCascadeDimension::Dim2D;

    const auto schedule = BuildCascadeSchedule(grid.Config);
    const size_t cascadeCount = schedule.size();
    grid.Levels.resize(cascadeCount);

    uint32_t totalSamples = 0u;
    uint32_t sanitizedCount = 0u;
    const float radClamp = IsFinitePositive(config.RadianceClamp) ? config.RadianceClamp : kRadianceCascadesDefaultClamp;

    // 1. Trace every cascade interval independently.
    for (size_t c = 0u; c < cascadeCount; ++c)
    {
        RadianceCascadeLevel2D& level = grid.Levels[c];
        level.Interval = schedule[c];
        const size_t probeCount = static_cast<size_t>(level.Interval.GridWidth) * level.Interval.GridHeight;
        const size_t sampleCount = probeCount * level.Interval.RayCount;
        level.Samples.resize(sampleCount);
        totalSamples += static_cast<uint32_t>(sampleCount);

        const bool isTopCascade = (c + 1u == cascadeCount);
        for (uint32_t py = 0u; py < level.Interval.GridHeight; ++py)
        {
            for (uint32_t px = 0u; px < level.Interval.GridWidth; ++px)
            {
                const Mathematics::Vector2 origin = ProbeWorldPos2D(level.Interval, px, py);
                const size_t baseIdx =
                    (static_cast<size_t>(py) * level.Interval.GridWidth + px) * level.Interval.RayCount;
                for (uint32_t r = 0u; r < level.Interval.RayCount; ++r)
                {
                    const Mathematics::Vector2 dir = ComputeProbeDirection2D(r, level.Interval.RayCount);
                    const float tStart = (c == 0u) ? config.RayBias : level.Interval.TraceTStart;
                    const RadianceIntervalSample sample = TraceAnalyticInterval2D(
                        scene, origin, dir, tStart, level.Interval.TraceTEnd, isTopCascade, radClamp);
                    level.Samples[baseIdx + r] = SanitizeRadianceInterval(sample, radClamp, &sanitizedCount);
                }
            }
        }
    }

    // 2. Hierarchical coarse-to-fine bilinear merge (c = N-2 down to 0).
    for (size_t rev = 1u; rev < cascadeCount; ++rev)
    {
        const size_t c = cascadeCount - 1u - rev;
        RadianceCascadeLevel2D& curr = grid.Levels[c];
        const RadianceCascadeLevel2D& upper = grid.Levels[c + 1u];
        const uint32_t branch = GetCascadeAngularBranching(RadianceCascadeDimension::Dim2D);
        const float invBranch = 1.0f / static_cast<float>(branch);

        for (uint32_t py = 0u; py < curr.Interval.GridHeight; ++py)
        {
            for (uint32_t px = 0u; px < curr.Interval.GridWidth; ++px)
            {
                const Mathematics::Vector2 currPos = ProbeWorldPos2D(curr.Interval, px, py);
                const Mathematics::Vector2 upperLocal(currPos.x / upper.Interval.ProbeSpacing - 0.5f,
                                                      currPos.y / upper.Interval.ProbeSpacing - 0.5f);
                const BilinearProbeWeights2D weights =
                    ComputeBilinearWeights2D(upperLocal, upper.Interval.GridWidth, upper.Interval.GridHeight);

                const size_t baseIdx =
                    (static_cast<size_t>(py) * curr.Interval.GridWidth + px) * curr.Interval.RayCount;

                for (uint32_t r = 0u; r < curr.Interval.RayCount; ++r)
                {
                    const RadianceIntervalSample nearBase = curr.Samples[baseIdx + r];
                    Mathematics::Vector3 accumRadiance(0.0f, 0.0f, 0.0f);
                    float accumTransmittance = 0.0f;

                    for (uint32_t b = 0u; b < 4u; ++b)
                    {
                        const float wb = weights.Weights[b];
                        if (wb <= 0.0f)
                            continue;

                        RadianceIntervalSample effectiveNear = nearBase;
                        if (config.UseBilinearFix)
                        {
                            // Connect the ray interval start on this probe directly to the upper probe's interval start
                            // to prevent thin-wall bilinear leaking while preserving angular alignment.
                            const Mathematics::Vector2 upperPos =
                                ProbeWorldPos2D(upper.Interval, weights.ProbeX[b], weights.ProbeY[b]);
                            const Mathematics::Vector2 rayDir = ComputeProbeDirection2D(r, curr.Interval.RayCount);
                            const float nearStart = (c == 0u) ? config.RayBias : curr.Interval.TraceTStart;
                            const Mathematics::Vector2 pStart = currPos + nearStart * rayDir;
                            const Mathematics::Vector2 pEnd = upperPos + upper.Interval.TraceTStart * rayDir;
                            const Mathematics::Vector2 delta = pEnd - pStart;
                            const float dist = delta.Length();
                            if (dist > kEpsilon)
                            {
                                const Mathematics::Vector2 dirToUpper = delta / dist;
                                effectiveNear = TraceAnalyticInterval2D(scene, pStart, dirToUpper, 0.0f, dist, false,
                                                                        radClamp);
                            }
                        }

                        RadianceIntervalSample upperAvg{};
                        upperAvg.Transmittance = 0.0f;
                        for (uint32_t k = 0u; k < branch; ++k)
                        {
                            const RadianceIntervalSample child =
                                FetchSample2D(upper, weights.ProbeX[b], weights.ProbeY[b], r * branch + k);
                            upperAvg.Radiance = upperAvg.Radiance + invBranch * child.Radiance;
                            upperAvg.Transmittance += invBranch * child.Transmittance;
                        }

                        const RadianceIntervalSample merged =
                            MergeRadianceInterval(effectiveNear, upperAvg, radClamp, &sanitizedCount);
                        accumRadiance = accumRadiance + wb * merged.Radiance;
                        accumTransmittance += wb * merged.Transmittance;
                    }

                    curr.Samples[baseIdx + r] =
                        SanitizeRadianceInterval({accumRadiance, accumTransmittance}, radClamp, &sanitizedCount);
                }
            }
        }
    }

    if (outDiagnostics != nullptr)
    {
        float maxRad = 0.0f;
        if (!grid.Levels.empty())
        {
            for (const auto& s : grid.Levels[0].Samples)
            {
                maxRad = std::max(maxRad, std::max(s.Radiance.x, std::max(s.Radiance.y, s.Radiance.z)));
            }
        }
        outDiagnostics->CascadeCount = static_cast<uint32_t>(cascadeCount);
        outDiagnostics->TotalSamples = totalSamples;
        outDiagnostics->NonFiniteSanitized = sanitizedCount;
        outDiagnostics->MaxRadiance = maxRad;
        outDiagnostics->TotalCoveredDistance = schedule.empty() ? 0.0f : schedule.back().TEnd;
    }

    return grid;
}

Mathematics::Vector3 SampleRadianceField2D(const RadianceCascadeGrid2D& grid, const Mathematics::Vector2& position)
{
    if (grid.Levels.empty() || grid.Levels[0].Interval.RayCount == 0u)
        return Mathematics::Vector3(0.0f, 0.0f, 0.0f);

    const RadianceCascadeLevel2D& c0 = grid.Levels[0];
    const Mathematics::Vector2 local(position.x / c0.Interval.ProbeSpacing - 0.5f,
                                       position.y / c0.Interval.ProbeSpacing - 0.5f);
    const BilinearProbeWeights2D weights =
        ComputeBilinearWeights2D(local, c0.Interval.GridWidth, c0.Interval.GridHeight);

    const float invRays = 1.0f / static_cast<float>(c0.Interval.RayCount);
    Mathematics::Vector3 total(0.0f, 0.0f, 0.0f);
    for (uint32_t b = 0u; b < 4u; ++b)
    {
        const float wb = weights.Weights[b];
        if (wb <= 0.0f)
            continue;
        Mathematics::Vector3 probeSum(0.0f, 0.0f, 0.0f);
        for (uint32_t r = 0u; r < c0.Interval.RayCount; ++r)
        {
            const RadianceIntervalSample s = FetchSample2D(c0, weights.ProbeX[b], weights.ProbeY[b], r);
            probeSum = probeSum + s.Radiance;
        }
        total = total + (wb * invRays) * probeSum;
    }
    return total;
}

Mathematics::Vector3 IntegrateBruteForce2D(const AnalyticScene2D& scene, const Mathematics::Vector2& position,
                                           uint32_t rayCount, float maxDistance, float radianceClamp)
{
    const uint32_t safeRays = std::max(1u, rayCount);
    const float invRays = 1.0f / static_cast<float>(safeRays);
    Mathematics::Vector3 total(0.0f, 0.0f, 0.0f);
    for (uint32_t r = 0u; r < safeRays; ++r)
    {
        const Mathematics::Vector2 dir = ComputeProbeDirection2D(r, safeRays);
        const RadianceIntervalSample s =
            TraceAnalyticInterval2D(scene, position, dir, 0.001f, maxDistance, true, radianceClamp);
        total = total + invRays * s.Radiance;
    }
    return total;
}

} // namespace GameEngine::Engine::Renderer
