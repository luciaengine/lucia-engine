#ifndef GE_CLUSTER_LOD_HZB_GLSL
#define GE_CLUSTER_LOD_HZB_GLSL

// Reverse-Z sphere visibility test against a MIN-reduced HZB pyramid using
// ClusterLOD's combined viewProj matrix and world-space camera position.
// Returns true when the sphere can be visible (kept), false when occluded.
bool GE_ClusterPassesHzb(vec3 worldCenter, float worldRadius, mat4 viewProj, vec3 cameraPos, float nearPlane,
                         uint hzbMipCount, sampler2D hzbTex)
{
    if (hzbMipCount == 0u)
        return true;

    vec4 clipCenter = viewProj * vec4(worldCenter, 1.0);
    if (clipCenter.w <= nearPlane + worldRadius)
        return true;

    vec3 ndcCenter = clipCenter.xyz / clipCenter.w;
    vec2 centerUv = vec2(ndcCenter.x * 0.5 + 0.5, 0.5 - ndcCenter.y * 0.5);
    float halfExtentUv = (worldRadius / max(clipCenter.w - worldRadius, nearPlane)) * 0.5;
    vec2 uvMin = centerUv - vec2(halfExtentUv);
    vec2 uvMax = centerUv + vec2(halfExtentUv);
    if (any(lessThan(uvMin, vec2(0.0))) || any(greaterThan(uvMax, vec2(1.0))))
        return true;

    vec2 hzbSize = max(vec2(textureSize(hzbTex, 0)), vec2(1.0));
    vec2 rectPx = (uvMax - uvMin) * hzbSize;
    int maxMip = max(int(hzbMipCount) - 1, 0);
    int mip = clamp(int(ceil(log2(max(max(rectPx.x, rectPx.y), 1.0)))), 0, maxMip);

    float farthest = min(
        min(textureLod(hzbTex, uvMin, float(mip)).r, textureLod(hzbTex, uvMax, float(mip)).r),
        min(textureLod(hzbTex, vec2(uvMin.x, uvMax.y), float(mip)).r,
            textureLod(hzbTex, vec2(uvMax.x, uvMin.y), float(mip)).r));

    vec3 toCenter = worldCenter - cameraPos;
    float dist = length(toCenter);
    vec3 frontPos = dist > 1.0e-5 ? (worldCenter - (toCenter / dist) * worldRadius) : worldCenter;
    vec4 frontClip = viewProj * vec4(frontPos, 1.0);
    float nearest = frontClip.w > 1.0e-5 ? (frontClip.z / frontClip.w) : 1.0;

    return nearest + 1.0e-5 >= farthest;
}

#endif
