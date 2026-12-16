#version 450

// Adapted from felixpy/tailfin (MIT License, Copyright (c) 2026 Felix Yang).
// Packs (0.0, cloudTransmittance, cloudHitDistanceMeters, 0.0) into CloudFrontMask
// for GE_ApplyCloudsInFront (forward_fog.glsl) in transmissive/blended forward passes.

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oFrontMask;

layout(set = 0, binding = 0) uniform sampler2D uClouds;

layout(set = 0, binding = 1, std140) uniform ViewParamsBlock
{
#define GE_VP_MAT4(name) mat4 name;
#define GE_VP_VEC4(name) vec4 name;
#include "../../Rendering/Shaders/Includes/view_params_fields.glsl"
#undef GE_VP_VEC4
#undef GE_VP_MAT4
} ViewParams;
#include "../../Rendering/Shaders/Includes/view_origin.glsl"
#include "Includes/volumetric_clouds_common.glsl"

layout(set = 0, binding = 2, std140) uniform CloudParamsBlock
{
    GE_CLOUD_PARAMS_FIELDS
} CloudParams;

void main()
{
    float cloudT = clamp(textureLod(uClouds, vUV, 0.0).a, 0.0, 1.0);

    vec2 ndc = vec2(vUV.x * 2.0 - 1.0, (1.0 - vUV.y) * 2.0 - 1.0);
    vec4 pV = ViewParams.ge_invProj * vec4(ndc, 0.5, 1.0);
    pV.xyz /= max(pV.w, 1e-6);
    vec3 rdWorld = normalize(mat3(ViewParams.ge_invViewRel) * normalize(pV.xyz));
    float roWorldY = ViewParams.ge_cameraPosRel.y + GE_ViewOriginOf(ViewParams.ge_renderOrigin).y;

    vec2 layer = TailfinIntersectLayer(roWorldY, rdWorld.y,
                                       max(100.0, CloudParams.cloudBase - 360.0),
                                       CloudParams.cloudTop + 160.0);
    float hitDist = (layer.y > layer.x)
                        ? clamp(layer.x + (layer.y - layer.x) * 0.36, 40.0, GE_CLOUD_MAX_DIST)
                        : GE_CLOUD_MAX_DIST;
    oFrontMask = vec4(0.0, cloudT, hitDist, 0.0);
}
