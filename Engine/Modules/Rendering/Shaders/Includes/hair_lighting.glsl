#ifndef GE_HAIR_LIGHTING_GLSL
#define GE_HAIR_LIGHTING_GLSL

#include "screen_position.glsl"

const uint kHairTileSize = 16u;
const uint kHairMaxStrandsPerTile = 256u;
const uint kHairSegmentIndexBits = 10u;
const uint kHairSegmentIndexMask = (1u << kHairSegmentIndexBits) - 1u;
const uint kHairMaxStrandIndex = (1u << (32u - kHairSegmentIndexBits)) - 1u;
const uint kHairKBufferCapacity = 8u;
const float kHairMinClipW = 1e-4;
const float kHairAaFilterWidthPx = 1.0;

// Hair LOD tier identifiers mirroring Engine::Renderer::HairLodTier.
const uint kHairLodStrands = 0u;
const uint kHairLodCards = 1u;
const uint kHairLodMesh = 2u;
const uint kHairLodCulled = 3u;

float HairComputeScreenCoverage(float boundingRadius, float cameraDistance, float projScaleY)
{
    return clamp((max(boundingRadius, 0.0) * max(projScaleY, 0.01)) / max(cameraDistance, 1e-4), 0.0, 1.0);
}

uint HairSelectLodTier(
    float cameraDistance,
    float screenCoverage,
    uint previousTier,
    vec3 maxDistances,
    vec3 minCoverages,
    float hysteresisRatio)
{
    const float h = clamp(hysteresisRatio, 0.0, 0.45);
    const float d = max(cameraDistance, 0.0);
    const float c = clamp(screenCoverage, 0.0, 1.0);

    const float dS = max(maxDistances.x, 0.1);
    const float dC = max(maxDistances.y, dS);
    const float dM = max(maxDistances.z, dC);

    const float cS = clamp(minCoverages.x, 0.0, 1.0);
    const float cC = min(clamp(minCoverages.y, 0.0, 1.0), cS);
    const float cM = min(clamp(minCoverages.z, 0.0, 1.0), cC);

    const uint distDown = (d <= dS * (1.0 + h)) ? 0u : ((d <= dC * (1.0 + h)) ? 1u : ((d <= dM * (1.0 + h)) ? 2u : 3u));
    const uint covDown = (c >= cS * (1.0 - h)) ? 0u : ((c >= cC * (1.0 - h)) ? 1u : ((c >= cM * (1.0 - h)) ? 2u : 3u));
    const uint downTier = max(distDown, covDown);

    const uint distUp = (d <= dS * (1.0 - h)) ? 0u : ((d <= dC * (1.0 - h)) ? 1u : ((d <= dM * (1.0 - h)) ? 2u : 3u));
    const uint covUp = (c >= cS * (1.0 + h)) ? 0u : ((c >= cC * (1.0 + h)) ? 1u : ((c >= cM * (1.0 + h)) ? 2u : 3u));
    const uint upTier = max(distUp, covUp);

    if (downTier > previousTier)
        return downTier;
    if (upTier < previousTier)
        return upTier;
    return previousTier;
}

struct HairStrandVertexGPU
{
    vec4 positionInvMass;
    vec4 prevPositionRestLen;
    vec4 velocityThickness;
    vec4 tangentAndCoord;
};

struct HairStrandHeaderGPU
{
    uint firstVertex;
    uint vertexCount;
    uint materialIndex;
    uint flags;
};

struct HairMaterialParamsGPU
{
    vec4 baseColorAlpha;
    vec4 absorptionAndRoughnessM;  // xyz = melanin absorption, w = longitudinal beta_M
    vec4 azimuthalTiltIorScatter;  // x = beta_N, y = cuticleTilt, z = ior, w = dualScatterWeight
    vec4 sunColorAndIntensity;
    vec4 wetnessParams;  // x = wetness, y = wet beta_M, z = water film IOR, w = clump darkening
};

layout(set = 0, binding = 0, std140) uniform ShadeParamsBlock
{
    mat4 uViewProj;
    vec4 uCameraPosAndNear;    // xyz = cameraPos, w = nearPlane
    vec4 uSunDirAndIntensity;  // xyz = sunDir, w = intensity
    vec4 uAmbientAndFlags;     // rgb = ambientColor, w = hasDepth
    vec4 uOpacityBounds;       // xyz = center, w = inverse diameter, zero disables shadows
    uvec4 uViewportAndCounts;  // x = width, y = height, z = strandCount, w = materialCount
};

layout(std430, set = 0, binding = 3) readonly buffer HeadersBlock
{
    HairStrandHeaderGPU headers[];
} uHeaders;
layout(std430, set = 0, binding = 4) readonly buffer VerticesBlock
{
    HairStrandVertexGPU vertices[];
} uVertices;
layout(std430, set = 0, binding = 5) readonly buffer MaterialsBlock
{
    HairMaterialParamsGPU materials[];
} uMaterials;

uint HairPackBinnedSegment(uint strandIndex, uint segmentIndex)
{
    return (strandIndex << kHairSegmentIndexBits) | (segmentIndex & kHairSegmentIndexMask);
}

uint HairUnpackStrandIndex(uint packedSegment)
{
    return packedSegment >> kHairSegmentIndexBits;
}

uint HairUnpackSegmentIndex(uint packedSegment)
{
    return packedSegment & kHairSegmentIndexMask;
}

uvec2 HairComputeTileGrid(uvec2 viewportExtent)
{
    return (viewportExtent + uvec2(kHairTileSize - 1u)) / kHairTileSize;
}

float HairComputePixelRadius(float worldRadius, float clipW, float viewportHeight)
{
    return max((worldRadius / max(clipW, 0.05)) * viewportHeight * 0.65, 0.85);
}

// Abramowitz & Stegun 7.1.26 approximation for erf(x), max error < 1.5e-7.
float HairErf(float x)
{
    const float s = sign(x);
    const float a = abs(x);
    const float t = 1.0 / (1.0 + 0.3275911 * a);
    const float poly =
        (((((1.061405429 * t - 1.453152027) * t) + 1.421413741) * t - 0.284496736) * t + 0.254829592) * t;
    return s * (1.0 - poly * exp(-a * a));
}

// Analytic sub-pixel strand coverage using a Gaussian pixel filter (sigma = aaWidth / sqrt(2 * pi)).
// Conserves thin-strand diameter energy (C(0, r) ~ 2r as r -> 0) and gives C0 support at r + aaWidth.
float HairAnalyticCoverage(float distPx, float pixelRadius, float aaWidth)
{
    const float r = max(pixelRadius, 0.0);
    const float w = max(aaWidth, 1e-4);
    if (r <= 1e-6 || distPx >= r + w)
        return 0.0;
    const float invSqrt2Sigma = 1.77245385 / w; // sqrt(pi) / w
    const float raw = 0.5 * (HairErf((r - distPx) * invSqrt2Sigma) + HairErf((r + distPx) * invSqrt2Sigma));
    const float edgeFade = 1.0 - smoothstep(r + 0.65 * w, r + w, distPx);
    return clamp(raw * edgeFade, 0.0, 1.0);
}

// Clips a world-space strand segment against the minimum clip-space W plane and projects to pixel space.
// outU0/outU1 record the clipped parameter interval in [0, 1] along the original world-space segment.
bool HairClipAndProjectSegment(
    vec3 worldA,
    vec3 worldB,
    vec2 viewportExtent,
    out vec2 outP0,
    out vec2 outP1,
    out vec3 outNdc0,
    out vec3 outNdc1,
    out float outW0,
    out float outW1,
    out float outU0,
    out float outU1)
{
    vec4 c0 = uViewProj * vec4(worldA, 1.0);
    vec4 c1 = uViewProj * vec4(worldB, 1.0);
    outU0 = 0.0;
    outU1 = 1.0;

    const bool behind0 = (c0.w <= kHairMinClipW);
    const bool behind1 = (c1.w <= kHairMinClipW);
    if (behind0 && behind1)
        return false;

    if (behind0)
    {
        const float denom = max(c1.w - c0.w, 1e-6);
        const float s = clamp((kHairMinClipW - c0.w) / denom, 0.0, 1.0);
        c0 = mix(c0, c1, s);
        c0.w = kHairMinClipW;
        outU0 = s;
    }
    else if (behind1)
    {
        const float denom = max(c0.w - c1.w, 1e-6);
        const float s = clamp((kHairMinClipW - c1.w) / denom, 0.0, 1.0);
        c1 = mix(c1, c0, s);
        c1.w = kHairMinClipW;
        outU1 = 1.0 - s;
    }

    outW0 = c0.w;
    outW1 = c1.w;
    outNdc0 = c0.xyz / c0.w;
    outNdc1 = c1.xyz / c1.w;
    outP0 = GE_YUpNdcToViewportUV(outNdc0.xy) * viewportExtent;
    outP1 = GE_YUpNdcToViewportUV(outNdc1.xy) * viewportExtent;
    return true;
}

// Conservative slab intersection test between a 2D segment and an axis-aligned rectangle.
bool HairSegmentIntersectsRect(vec2 p0, vec2 p1, vec2 rectMin, vec2 rectMax)
{
    const vec2 d = p1 - p0;
    float tMin = 0.0;
    float tMax = 1.0;

    if (abs(d.x) < 1e-6)
    {
        if (p0.x < rectMin.x || p0.x > rectMax.x)
            return false;
    }
    else
    {
        const float invDx = 1.0 / d.x;
        float tx0 = (rectMin.x - p0.x) * invDx;
        float tx1 = (rectMax.x - p0.x) * invDx;
        if (tx0 > tx1)
        {
            const float tmp = tx0;
            tx0 = tx1;
            tx1 = tmp;
        }
        tMin = max(tMin, tx0);
        tMax = min(tMax, tx1);
        if (tMin > tMax)
            return false;
    }

    if (abs(d.y) < 1e-6)
    {
        if (p0.y < rectMin.y || p0.y > rectMax.y)
            return false;
    }
    else
    {
        const float invDy = 1.0 / d.y;
        float ty0 = (rectMin.y - p0.y) * invDy;
        float ty1 = (rectMax.y - p0.y) * invDy;
        if (ty0 > ty1)
        {
            const float tmp = ty0;
            ty0 = ty1;
            ty1 = tmp;
        }
        tMin = max(tMin, ty0);
        tMax = min(tMax, ty1);
        if (tMin > tMax)
            return false;
    }

    return true;
}

// Orthographic light coordinates. Depth increases away from the sun.
vec3 HairLightCoordinates(vec3 position)
{
    vec3 light = normalize(uSunDirAndIntensity.xyz + vec3(0.0, 1e-5, 0.0));
    vec3 axis = abs(light.y) < 0.99 ? vec3(0, 1, 0) : vec3(1, 0, 0);
    vec3 right = normalize(cross(axis, light));
    vec3 offset = (position - uOpacityBounds.xyz) * uOpacityBounds.w;
    return vec3(dot(offset, right), dot(offset, cross(light, right)), -dot(offset, light)) + 0.5;
}

#endif
