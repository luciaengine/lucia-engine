// Shared world-pass reader for WaterRipplePool shallow-water normal maps.
// Sampled at explicit mip 0 (safe in any control flow and WebGPU/tint).

#ifndef GE_WATER_RIPPLE_POOL_GLSL
#define GE_WATER_RIPPLE_POOL_GLSL

#include "frame_linear_clamp_sampler.glsl"
#if !defined(GE_COMPAT_PROFILE)
#include "bindless_textures.glsl"
#endif

#define GE_MAX_WATER_RIPPLE_POOLS 8u

struct WaterRipplePoolEntry
{
    vec4 BoundsXZ;    // (minX, minZ, 1 / spanX, 1 / spanZ)
    vec4 WaterParams; // (waterY, interactionHeightBand, normalStrength, peakAmplitude)
    uvec4 TextureMeta; // x = bindless index, y = 1 when bindless valid else 0
};

layout(set = 0, binding = 79) uniform texture2D ge_waterRipplePoolTex;
layout(std140, set = 0, binding = 80) uniform WaterRipplePoolUBO
{
    uvec4 uPoolCount; // x = active pool count (<= GE_MAX_WATER_RIPPLE_POOLS)
    WaterRipplePoolEntry uPools[GE_MAX_WATER_RIPPLE_POOLS];
} WaterRipplePool;

bool GE_ComputeRipplePoolCoords(vec3 worldPos, WaterRipplePoolEntry entry,
                                out vec2 outUv, out float outDy, out float outHeightBand)
{
    outUv = vec2(0.0);
    outDy = 0.0;
    outHeightBand = 0.05;
    if (entry.BoundsXZ.z <= 0.0 || entry.BoundsXZ.w <= 0.0 || entry.WaterParams.w <= 1e-5)
        return false;

    vec2 uv = (worldPos.xz - entry.BoundsXZ.xy) * entry.BoundsXZ.zw;
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0))))
        return false;

    float dy = abs(worldPos.y - entry.WaterParams.x);
    float heightBand = max(entry.WaterParams.y, 0.05);
    if (dy > heightBand)
        return false;

    outUv = uv;
    outDy = dy;
    outHeightBand = heightBand;
    return true;
}

vec2 GE_RippleNormalToFadedSlope(vec3 packedNormal, vec2 uv, float dy, float heightBand)
{
    vec3 n = packedNormal * 2.0 - 1.0;
    vec2 edge = min(uv, 1.0 - uv);
    float edgeFade = smoothstep(0.0, 0.08, min(edge.x, edge.y));
    float bandFade = 1.0 - smoothstep(heightBand * 0.65, heightBand, dy);
    return (n.xz / max(n.y, 0.25)) * (edgeFade * bandFade);
}

// Returns accumulated world-space surface slope (nx, nz) from active WaterRipplePool normal maps at worldPos,
// faded smoothly near each pool boundary and vertical interaction band.
vec2 GE_SampleWaterRipplePoolSlope(vec3 worldPos)
{
    uint count = min(WaterRipplePool.uPoolCount.x, GE_MAX_WATER_RIPPLE_POOLS);
    if (count == 0u)
        return vec2(0.0);

#if !defined(GE_COMPAT_PROFILE)
    vec2 totalSlope = vec2(0.0);
    for (uint i = 0u; i < GE_MAX_WATER_RIPPLE_POOLS; ++i)
    {
        if (i >= count)
            break;
        WaterRipplePoolEntry entry = WaterRipplePool.uPools[i];
        vec2 uv;
        float dy;
        float heightBand;
        if (!GE_ComputeRipplePoolCoords(worldPos, entry, uv, dy, heightBand))
            continue;

        vec3 packedN;
        if (entry.TextureMeta.y != 0u)
            packedN = textureLod(sampler2D(ge_BindlessTextures[nonuniformEXT(entry.TextureMeta.x)],
                                           ge_linearClampSampler), uv, 0.0).xyz;
        else if (i == 0u)
            packedN = textureLod(sampler2D(ge_waterRipplePoolTex, ge_linearClampSampler), uv, 0.0).xyz;
        else
            continue;

        totalSlope += GE_RippleNormalToFadedSlope(packedN, uv, dy, heightBand);
    }
    return totalSlope;
#else
    WaterRipplePoolEntry entry = WaterRipplePool.uPools[0];
    vec2 uv;
    float dy;
    float heightBand;
    if (!GE_ComputeRipplePoolCoords(worldPos, entry, uv, dy, heightBand))
        return vec2(0.0);
    vec3 packedN = textureLod(sampler2D(ge_waterRipplePoolTex, ge_linearClampSampler), uv, 0.0).xyz;
    return GE_RippleNormalToFadedSlope(packedN, uv, dy, heightBand);
#endif
}

#endif // GE_WATER_RIPPLE_POOL_GLSL
