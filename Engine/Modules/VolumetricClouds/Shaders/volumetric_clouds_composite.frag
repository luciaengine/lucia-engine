#version 450

// Adapted from felixpy/tailfin (MIT License, Copyright (c) 2026 Felix Yang).
// Folds temporally resolved full-RGB Tailfin clouds (rgb = premultiplied cloud radiance,
// a = Beer transmittance) over the scene alongside Lucia height fog and pre-exposure.

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;

layout(set = 0, binding = 0) uniform sampler2D uSceneColor;
layout(set = 0, binding = 1) uniform sampler2D uClouds;
// The view's exposure state (ExposureHistory). The scene is stored at the frame's
// pre-exposure P; cloud in-scatter is absolute and joins it multiplied by P.
#define GE_EXPOSURE_HISTORY_BINDING 3
#include "../../Rendering/Shaders/Includes/exposure_history.glsl"
#include "../../Rendering/Shaders/Includes/reverse_z.glsl"
#include "../../Rendering/Shaders/Includes/view_origin.glsl"
#include "Includes/volumetric_clouds_common.glsl"

layout(set = 0, binding = 2, std140) uniform CloudCompositeParamsBlock
{
    GE_CLOUD_PARAMS_FIELDS
} CloudParams;

layout(set = 0, binding = 4) uniform sampler2D uDepth;
layout(set = 0, binding = 5, std140) uniform ViewParamsBlock
{
#define GE_VP_MAT4(name) mat4 name;
#define GE_VP_VEC4(name) vec4 name;
#include "../../Rendering/Shaders/Includes/view_params_fields.glsl"
#undef GE_VP_VEC4
#undef GE_VP_MAT4
} ViewParams;
layout(set = 0, binding = 6, std140) uniform HeightFogParamsBlock
{
#include "../../Rendering/Shaders/Includes/height_fog_params_fields.glsl"
} HeightFogParams;
layout(set = 0, binding = 7) uniform sampler2D uSkyBackdrop;
#define GE_HEIGHT_FOG_BACKDROP uSkyBackdrop
#include "../../Rendering/Shaders/Includes/height_fog_pixel.glsl"

void main()
{
    vec4 scene = texture(uSceneColor, vUV);
    vec4 clouds = texture(uClouds, vUV);

    ivec2 depthSize = textureSize(uDepth, 0);
    ivec2 pixel = ivec2(clamp(vUV * vec2(depthSize), vec2(0.0), vec2(depthSize) - vec2(1.0)));
    float rawDepth = texelFetch(uDepth, pixel, 0).r;

    float cloudMask = 1.0;
    if (!IsBackgroundDepth(rawDepth))
    {
        vec2 ndc = vec2(vUV.x * 2.0 - 1.0, (1.0 - vUV.y) * 2.0 - 1.0);
        vec4 pV = ViewParams.ge_invProj * vec4(ndc, rawDepth, 1.0);
        pV.xyz /= max(pV.w, 1e-6);
        cloudMask = smoothstep(2.5, 5.8, length(pV.xyz));
    }

    float cloudTransmittance = mix(1.0, clamp(clouds.a, 0.0, 1.0), cloudMask);
    vec3 cloudRadiance = max(clouds.rgb, vec3(0.0)) * cloudMask;

    vec3 fogScattering = vec3(0.0);
    float fogTransmittance = 1.0;
    if (cloudTransmittance < 1.0 || dot(cloudRadiance, cloudRadiance) > 0.0)
        GE_HeightFogAtPixel(vUV, rawDepth, fogScattering, fogTransmittance);

    vec3 rgb = scene.rgb * cloudTransmittance +
               (cloudRadiance * fogTransmittance + fogScattering * (1.0 - cloudTransmittance)) * GE_PreExposure();
    oColor = vec4(max(rgb, vec3(0.0)), scene.a);
}
