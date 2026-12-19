// Conservative reverse-Z test against the farthest-depth prepass pyramid.
// Any uncovered sample, near-plane crossing or invalid projection keeps the box.
#ifndef GE_BOX_OCCLUSION_GLSL
#define GE_BOX_OCCLUSION_GLSL
#include "Includes/compat_profile.glsl"

bool GE_BoxOccluded(sampler2D pyramid, mat4 viewProjectionRel, vec3 boundsMin, vec3 boundsMax)
{
    vec2 ndcMin = vec2(1.0);
    vec2 ndcMax = vec2(-1.0);
    float nearestDepth = 0.0;
    for (uint corner = 0u; corner < 8u; ++corner)
    {
        const bvec3 high = notEqual(uvec3(corner) & uvec3(1u, 2u, 4u), uvec3(0u));
        const vec3 point = mix(boundsMin, boundsMax, high);
        const vec4 clip = viewProjectionRel * vec4(point, 1.0);
        // Clipped edges can be visible even when none of their corners are.
        if (!(clip.w > 0.0 && clip.z >= 0.0 && clip.z <= clip.w) || any(GE_IS_INF(clip)))
            return false;
        const vec3 ndc = clip.xyz / clip.w;
        if (any(GE_IS_INF(ndc)) || any(GE_IS_NAN(ndc)))
            return false;
        ndcMin = min(ndcMin, ndc.xy);
        ndcMax = max(ndcMax, ndc.xy);
        nearestDepth = max(nearestDepth, ndc.z);
    }

    const vec2 uvMin = clamp(vec2(ndcMin.x, -ndcMax.y) * 0.5 + 0.5, 0.0, 1.0);
    const vec2 uvMax = clamp(vec2(ndcMax.x, -ndcMin.y) * 0.5 + 0.5, 0.0, 1.0);
    const ivec2 size = textureSize(pyramid, 0);
    // Include a pixel on each edge for rasterization and projection rounding.
    const ivec2 first = clamp(ivec2(floor(uvMin * vec2(size))) - 1, ivec2(0), size - 1);
    const ivec2 last = clamp(ivec2(floor(uvMax * vec2(size))) + 1, ivec2(0), size - 1);
    const int span = max(last.x - first.x, last.y - first.y) + 1;
    const int mip = min(findMSB(span - 1) + 1, textureQueryLevels(pyramid) - 1);
    const ivec2 mipMax = textureSize(pyramid, mip) - 1;
    const ivec2 low = min(first >> mip, mipMax);
    const ivec2 high = min(last >> mip, mipMax);
    if (any(greaterThan(high - low, ivec2(1))))
        return false;

    float occluder = texelFetch(pyramid, low, mip).r;
    occluder = min(occluder, texelFetch(pyramid, ivec2(low.x, high.y), mip).r);
    occluder = min(occluder, texelFetch(pyramid, ivec2(high.x, low.y), mip).r);
    occluder = min(occluder, texelFetch(pyramid, high, mip).r);
    return nearestDepth + 1e-5 < occluder;
}
#endif
