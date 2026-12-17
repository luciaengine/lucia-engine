#ifndef GE_WORLD_POS_DEPTH_GLSL
#define GE_WORLD_POS_DEPTH_GLSL

#include "Includes/screen_position.glsl"

struct WorldPosDepthUnprojData
{
    mat4 invViewProj;
    mat4 prevInvViewProj;
    vec4 cameraPosAndFlags;     // xyz = cameraPos, w > 0.5 => R32_FLOAT depth unprojection
    vec4 prevCameraPosAndFlags; // xyz = prevCameraPos, w > 0.5 => R32_FLOAT prev depth unprojection
};

vec4 GE_ReconstructWorldPosFromDepth(
    sampler2D depthTex, ivec2 px, uvec2 screenSize, mat4 invViewProj, vec3 cameraPos)
{
    const ivec2 clampedPx = clamp(px, ivec2(0), ivec2(screenSize) - ivec2(1));
    const float rawDepth = texelFetch(depthTex, clampedPx, 0).r;
    if (rawDepth <= 1e-6)
        return vec4(0.0);
    const vec2 uv = (vec2(clampedPx) + vec2(0.5)) / vec2(screenSize);
    const vec2 ndc = GE_ViewportUVToYUpNdc(uv);
    const vec4 h = invViewProj * vec4(ndc, rawDepth, 1.0);
    const float invW = (abs(h.w) > 1e-6) ? (1.0 / h.w) : 1.0;
    const vec3 worldPos = h.xyz * invW;
    const float linearDist = max(length(worldPos - cameraPos), 1e-4);
    return vec4(worldPos, linearDist);
}

vec4 GE_FetchWorldPosDepth(
    sampler2D posOrDepthTex, ivec2 px, uvec2 screenSize, mat4 invViewProj, vec3 cameraPos, bool useDepth)
{
    if (useDepth)
        return GE_ReconstructWorldPosFromDepth(posOrDepthTex, px, screenSize, invViewProj, cameraPos);
    const ivec2 clampedPx = clamp(px, ivec2(0), ivec2(screenSize) - ivec2(1));
    return texelFetch(posOrDepthTex, clampedPx, 0);
}

vec4 GE_SampleWorldPosDepthUV(
    sampler2D posOrDepthTex, vec2 uv, mat4 invViewProj, vec3 cameraPos, bool useDepth)
{
    const uvec2 texSize = uvec2(textureSize(posOrDepthTex, 0));
    const ivec2 px = clamp(ivec2(floor(uv * vec2(texSize))), ivec2(0), ivec2(texSize) - ivec2(1));
    if (useDepth)
        return GE_ReconstructWorldPosFromDepth(posOrDepthTex, px, texSize, invViewProj, cameraPos);
    return texelFetch(posOrDepthTex, px, 0);
}

#endif
