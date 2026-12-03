// @category Sampling
// @version 1

// Coverage is half-open. Sample texel centers so a filtered valid texel cannot
// extend across a hole or wrap to the opposite edge of the capture.
bool SG_TerrainCaptureUV(vec3 position, vec2 originXZ, vec2 extentXZ, ivec2 size, out vec2 uv)
{
    uv = vec2(0.0);
    if (any(lessThanEqual(extentXZ, vec2(0.0))) || any(lessThanEqual(size, ivec2(0))))
        return false;
    vec2 local = (position.xz - originXZ) / extentXZ;
    if (!(all(greaterThanEqual(local, vec2(0.0))) && all(lessThan(local, vec2(1.0)))))
        return false;
    uv = (min(floor(local * vec2(size)), vec2(size - 1)) + 0.5) / vec2(size);
    uv.y = 1.0 - uv.y;
    return true;
}

void SG_DecodeTerrainCapture(vec4 surface, vec3 encodedNormal, out vec3 color, out vec3 normalWS, out float valid)
{
    valid = step(0.5, surface.a);
    color = valid > 0.0 ? surface.rgb : vec3(0.0);
    vec3 n = encodedNormal * 2.0 - 1.0;
    normalWS = valid > 0.0 && dot(n, n) > 0.0 ? normalize(n) : vec3(0.0, 1.0, 0.0);
}

#ifndef GE_STAGE_VERTEX
#include "Includes/frame_samplers.glsl"

layout(set = 0, binding = 70) uniform texture2D ge_terrainCaptureColor;
layout(set = 0, binding = 71) uniform texture2D ge_terrainCaptureNormal;
layout(std140, set = 0, binding = 72) uniform TerrainCaptureBounds
{
    vec4 MinimumAndExtentXZ;
} ge_terrainCaptureBounds;

// @sgnode SampleTerrainCapture
// @display "Sample Terrain Capture"
// @param position "World Position" hint=position
// @out color Ground Color
// @out normalWS World Normal
// @out valid Valid
// @stage fragment
void SG_SampleTerrainCapture(vec3 position, out vec3 color, out vec3 normalWS, out float valid)
{
    vec4 bounds = ge_terrainCaptureBounds.MinimumAndExtentXZ;
    ivec2 size = textureSize(sampler2D(ge_terrainCaptureColor, ge_pointClampSampler), 0);
    vec2 uv;
    bool covered = SG_TerrainCaptureUV(position, bounds.xy, bounds.zw, size, uv);
    vec4 surface = covered ? textureLod(sampler2D(ge_terrainCaptureColor, ge_pointClampSampler), uv, 0.0) : vec4(0.0);
    vec3 n = covered ? textureLod(sampler2D(ge_terrainCaptureNormal, ge_pointClampSampler), uv, 0.0).rgb
                     : vec3(0.5, 1.0, 0.5);
    SG_DecodeTerrainCapture(surface, n, color, normalWS, valid);
}
#endif
