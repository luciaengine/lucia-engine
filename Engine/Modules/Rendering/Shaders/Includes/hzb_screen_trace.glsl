#ifndef GE_HZB_SCREEN_TRACE_GLSL
#define GE_HZB_SCREEN_TRACE_GLSL

// Adapted from SamG-Coder/solstice (MIT License, Copyright (c) 2026 SamG-Coder).
// Hierarchical Reverse-Z screen-space DDA over a nearest-surface (MAX) depth pyramid.
// Advances to texel boundaries at the active mip level, ascending on empty tiles and
// descending when intersecting the tile's nearest depth plane.

#include "Includes/reverse_z.glsl"

const float kHzbScreenEdgeFade = 0.08;

struct GE_HzbScreenHit
{
    bool hit;
    float t;      // distance along world-space direction
    vec2 uv;      // target UV in [0, 1]^2
    float weight; // smooth edge fade in [0, 1]
};

GE_HzbScreenHit GE_HzbScreenMiss()
{
    GE_HzbScreenHit miss;
    miss.hit = false;
    miss.t = 0.0;
    miss.uv = vec2(0.0);
    miss.weight = 0.0;
    return miss;
}

vec3 GE_HzbProjectToScreen(mat4 unjitteredViewProj, vec4 viewportRect, vec3 posRel)
{
    vec4 clip = unjitteredViewProj * vec4(posRel, 1.0);
    vec3 ndc = clip.xyz / max(abs(clip.w), 1e-7);
    vec2 viewUv = vec2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
    return vec3(viewportRect.xy + viewUv * viewportRect.zw, ndc.z);
}

// Advances the ray to the next texel boundary at `mip` resolution or to the tile's nearest
// depth plane if closer. Returns true when the ray passed cleanly in front of the tile.
bool GE_HzbAdvanceRay(
    vec3 origin,
    vec3 invDirection,
    vec3 direction,
    vec2 mipPosition,
    vec2 invResolution,
    vec2 floorOffset,
    vec2 uvOffset,
    float surface,
    inout vec3 position,
    inout float t)
{
    vec3 planes = vec3((floor(mipPosition) + floorOffset) * invResolution + uvOffset, surface);
    vec3 crossing = (planes - origin) * invDirection;
    // Reverse-Z: only a ray losing depth (moving away from camera) can cross a depth plane from in front.
    crossing.z = direction.z < 0.0 ? crossing.z : 3.0e38;
    float tMin = min(min(crossing.x, crossing.y), crossing.z);
    bool inFront = surface < position.z;
    if (inFront)
    {
        t = tMin;
        position = origin + direction * tMin;
    }
    return inFront && tMin != crossing.z;
}

// Traces `originRel + dirRel * t` through `depthPyramid` (Reverse-Z MAX pyramid, mip 0 = full res).
// `depthTerms` is (m22, m32, m23, m33) from ViewParams (ge_depthTerms) for exact eye-distance thickness.
GE_HzbScreenHit GE_HzbTraceDepth(
    sampler2D depthPyramid,
    mat4 unjitteredViewProj,
    vec4 depthTerms,
    vec4 viewportRect,
    float nearPlane,
    vec3 originRel,
    vec3 dirRel,
    float maxDistance,
    uint maxSteps,
    float thickness)
{
    float distance = maxDistance;
    float w0 = (unjitteredViewProj * vec4(originRel, 1.0)).w;
    float dw = (unjitteredViewProj * vec4(originRel + dirRel, 1.0)).w - w0;
    if (dw < 0.0)
        distance = min(distance, (w0 - nearPlane * 2.0) / -dw);
    if (distance <= 0.0)
        return GE_HzbScreenMiss();

    float w1 = (unjitteredViewProj * vec4(originRel + dirRel * distance, 1.0)).w;
    if (w0 <= 0.0 || w1 <= 0.0)
        return GE_HzbScreenMiss();

    vec3 start = GE_HzbProjectToScreen(unjitteredViewProj, viewportRect, originRel);
    vec3 end = GE_HzbProjectToScreen(unjitteredViewProj, viewportRect, originRel + dirRel * distance);
    vec3 ray = end - start;
    if (dot(ray.xy, ray.xy) < 1.0e-12)
        return GE_HzbScreenMiss();

    vec3 invRay = vec3(
        abs(ray.x) > 1.0e-12 ? 1.0 / ray.x : 3.0e38,
        abs(ray.y) > 1.0e-12 ? 1.0 / ray.y : 3.0e38,
        abs(ray.z) > 1.0e-12 ? 1.0 / ray.z : 3.0e38);

    vec2 baseSize = vec2(textureSize(depthPyramid, 0));
    vec2 invBaseSize = 1.0 / max(baseSize, vec2(1.0));
    int topMip = max(textureQueryLevels(depthPyramid) - 1, 0);

    vec2 pixelOffset = 0.005 * invBaseSize;
    vec2 uvOffset = vec2(ray.x < 0.0 ? -pixelOffset.x : pixelOffset.x,
                         ray.y < 0.0 ? -pixelOffset.y : pixelOffset.y);
    vec2 floorOffset = vec2(ray.x < 0.0 ? 0.0 : 1.0,
                            ray.y < 0.0 ? 0.0 : 1.0);

    // Step off the origin texel so the ray does not self-intersect its starting surface.
    vec3 position = start;
    float t = 0.0;
    {
        vec2 planes = (floor(start.xy * baseSize) + floorOffset) * invBaseSize + uvOffset;
        vec2 crossing = (planes - start.xy) * invRay.xy;
        t = min(crossing.x, crossing.y);
        position = start + ray * t;
    }

    vec2 rectMin = viewportRect.xy;
    vec2 rectMax = viewportRect.xy + viewportRect.zw;

    int mip = 0;
    uint steps = 0u;
    while (mip >= 0 && steps < maxSteps)
    {
        if (t > 1.0 || any(lessThan(position.xy, rectMin)) || any(greaterThan(position.xy, rectMax)))
            return GE_HzbScreenMiss();

        ivec2 mipDims = max(textureSize(depthPyramid, mip), ivec2(1));
        vec2 resolution = vec2(mipDims);
        vec2 mipPosition = position.xy * resolution;
        ivec2 texel = clamp(ivec2(floor(mipPosition)), ivec2(0), mipDims - ivec2(1));
        float surface = texelFetch(depthPyramid, texel, mip).r;
        bool skipped = GE_HzbAdvanceRay(
            start, invRay, ray, mipPosition, 1.0 / resolution, floorOffset, uvOffset, surface, position, t);
        mip = skipped ? min(mip + 1, topMip) : (mip - 1);
        ++steps;
    }
    if (mip >= 0 || t > 1.0 || any(lessThan(position.xy, rectMin)) || any(greaterThan(position.xy, rectMax)))
        return GE_HzbScreenMiss();

    ivec2 baseDims = max(textureSize(depthPyramid, 0), ivec2(1));
    ivec2 pixel = clamp(ivec2(floor(position.xy * vec2(baseDims))), ivec2(0), baseDims - ivec2(1));
    float sceneDepth = texelFetch(depthPyramid, pixel, 0).r;
    if (IsBackgroundDepth(sceneDepth) || IsBackgroundDepth(position.z))
        return GE_HzbScreenMiss();

    float sceneDistance = LinearizeReverseZ(sceneDepth, depthTerms);
    float rayDistance = LinearizeReverseZ(position.z, depthTerms);
    if (rayDistance - sceneDistance > thickness + sceneDistance * 0.02)
        return GE_HzbScreenMiss();

    float s = (t * w0) / max((1.0 - t) * w1 + t * w0, 1e-7);
    vec2 viewUv = (position.xy - viewportRect.xy) / max(viewportRect.zw, vec2(1e-6));
    float edge = min(min(viewUv.x, 1.0 - viewUv.x), min(viewUv.y, 1.0 - viewUv.y));
    GE_HzbScreenHit hit;
    hit.hit = true;
    hit.t = s * distance;
    hit.uv = position.xy;
    hit.weight = smoothstep(0.0, kHzbScreenEdgeFade, edge);
    return hit;
}

#endif // GE_HZB_SCREEN_TRACE_GLSL
