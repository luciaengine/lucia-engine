// Shared world-pass reader for WaterRipplePool shallow-water normal maps.
// Sampled at explicit mip 0 (safe in any control flow and WebGPU/tint).

#ifndef GE_WATER_RIPPLE_POOL_GLSL
#define GE_WATER_RIPPLE_POOL_GLSL

#include "frame_linear_clamp_sampler.glsl"

layout(set = 0, binding = 79) uniform texture2D ge_waterRipplePoolTex;
layout(std140, set = 0, binding = 80) uniform WaterRipplePoolUBO
{
    vec4 uBoundsXZ;    // (minX, minZ, 1 / spanX, 1 / spanZ)
    vec4 uWaterParams; // (waterY, interactionHeightBand, normalStrength, peakAmplitude)
} WaterRipplePool;

// Returns world-space surface slope (nx, nz) baked by WaterRippleSimulation at worldPos,
// faded smoothly near the pool boundary and vertical interaction band.
vec2 GE_SampleWaterRipplePoolSlope(vec3 worldPos)
{
    if (WaterRipplePool.uBoundsXZ.z <= 0.0 || WaterRipplePool.uBoundsXZ.w <= 0.0 ||
        WaterRipplePool.uWaterParams.w <= 1e-5)
        return vec2(0.0);

    vec2 uv = (worldPos.xz - WaterRipplePool.uBoundsXZ.xy) * WaterRipplePool.uBoundsXZ.zw;
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0))))
        return vec2(0.0);

    float dy = abs(worldPos.y - WaterRipplePool.uWaterParams.x);
    float heightBand = max(WaterRipplePool.uWaterParams.y, 0.05);
    if (dy > heightBand)
        return vec2(0.0);

    vec3 n = textureLod(sampler2D(ge_waterRipplePoolTex, ge_linearClampSampler), uv, 0.0).xyz * 2.0 - 1.0;
    vec2 edge = min(uv, 1.0 - uv);
    float edgeFade = smoothstep(0.0, 0.08, min(edge.x, edge.y));
    float bandFade = 1.0 - smoothstep(heightBand * 0.65, heightBand, dy);
    return (n.xz / max(n.y, 0.25)) * (edgeFade * bandFade);
}

#endif // GE_WATER_RIPPLE_POOL_GLSL
