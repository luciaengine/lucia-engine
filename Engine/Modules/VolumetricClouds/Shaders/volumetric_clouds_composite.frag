#version 450

// Adapted from felixpy/tailfin (MIT License, Copyright (c) 2026 Felix Yang).
// Folds temporally resolved full-RGB Tailfin clouds (rgb = premultiplied cloud radiance,
// a = Beer transmittance) over the scene alongside Lucia height fog and pre-exposure.
// Includes analytic MSAA sky-subsample cloud reconstruction on foreground silhouette pixels.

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
    ivec2 cloudSize = max(textureSize(uClouds, 0), ivec2(1));
    ivec2 cloudPixel = ivec2(clamp(vUV * vec2(cloudSize), vec2(0.0), vec2(cloudSize) - vec2(1.0)));
    vec4 clouds = texelFetch(uClouds, cloudPixel, 0);

    ivec2 depthSize = max(textureSize(uDepth, 0), ivec2(1));
    ivec2 pixel = ivec2(clamp(vUV * vec2(depthSize), vec2(0.0), vec2(depthSize) - vec2(1.0)));
    float rawDepth = texelFetch(uDepth, pixel, 0).r;

    float preExp = GE_PreExposure();
    float cloudMask = 1.0;
    if (!IsBackgroundDepth(rawDepth))
    {
        vec2 ndc = vec2(vUV.x * 2.0 - 1.0, (1.0 - vUV.y) * 2.0 - 1.0);
        vec4 pV = ViewParams.ge_invProj * vec4(ndc, rawDepth, 1.0);
        pV.xyz /= max(pV.w, 1e-6);
        float pixelDist = length(pV.xyz);
        float roWorldY = ViewParams.ge_cameraPosRel.y + GE_ViewOriginOf(ViewParams.ge_renderOrigin).y;
        float slabMin = max(100.0, CloudParams.cloudBase - 360.0);
        float slabMax = CloudParams.cloudTop + 160.0;
        float distToSlab = (roWorldY < slabMin) ? (slabMin - roWorldY)
                         : ((roWorldY > slabMax) ? (roWorldY - slabMax) : 0.0);
        float cloudNearestDist = min(240.0, distToSlab);
        cloudMask = (cloudNearestDist > 0.0)
                        ? smoothstep(max(0.0, cloudNearestDist - 4.0), cloudNearestDist, pixelDist)
                        : smoothstep(2.5, 5.8, pixelDist);
    }

    float cloudTransmittance = mix(1.0, clamp(clouds.a, 0.0, 1.0), cloudMask);
    vec3 cloudRadiance = max(clouds.rgb, vec3(0.0)) * cloudMask;

    // Hardware MSAA resolves fractional foreground+sky silhouettes in uSceneColor while
    // View.DepthResolved holds a single nearest depth sample. Reconstruct the sky subsample
    // share analytically so unclouded sky subsamples never leave a stair-stepped rim.
    if (!IsBackgroundDepth(rawDepth) && cloudTransmittance > 0.999)
    {
        ivec2 sceneSize = max(textureSize(uSceneColor, 0), ivec2(1));
        ivec2 scenePixel = ivec2(clamp(vUV * vec2(sceneSize), vec2(0.0), vec2(sceneSize) - vec2(1.0)));

        const ivec2 kCardinals[4] = ivec2[4](ivec2(-1, 0), ivec2(1, 0), ivec2(0, -1), ivec2(0, 1));
        vec3 skyScene = vec3(0.0);
        vec4 skyCloud = vec4(0.0);
        int skyCount = 0;
        for (int i = 0; i < 4; ++i)
        {
            ivec2 nPx = clamp(pixel + kCardinals[i], ivec2(0), depthSize - ivec2(1));
            float nDepth = texelFetch(uDepth, nPx, 0).r;
            if (IsBackgroundDepth(nDepth))
            {
                ivec2 nScenePx = clamp(scenePixel + kCardinals[i], ivec2(0), sceneSize - ivec2(1));
                ivec2 nCloudPx = clamp(cloudPixel + kCardinals[i], ivec2(0), cloudSize - ivec2(1));
                skyScene += texelFetch(uSceneColor, nScenePx, 0).rgb;
                skyCloud += texelFetch(uClouds, nCloudPx, 0);
                ++skyCount;
            }
        }

        if (skyCount > 0)
        {
            float invSky = 1.0 / float(skyCount);
            skyScene *= invSky;
            skyCloud *= invSky;

            if (skyCloud.a < 0.999 || dot(skyCloud.rgb, skyCloud.rgb) > 1e-8)
            {
                vec3 bestObjScene = vec3(0.0);
                float bestDistSq = -1.0;
                for (int oy = -1; oy <= 1; ++oy)
                {
                    for (int ox = -1; ox <= 1; ++ox)
                    {
                        if (ox == 0 && oy == 0)
                            continue;
                        ivec2 nPx = clamp(pixel + ivec2(ox, oy), ivec2(0), depthSize - ivec2(1));
                        if (!IsBackgroundDepth(texelFetch(uDepth, nPx, 0).r))
                        {
                            ivec2 nScenePx = clamp(scenePixel + ivec2(ox, oy), ivec2(0), sceneSize - ivec2(1));
                            vec3 objCol = texelFetch(uSceneColor, nScenePx, 0).rgb;
                            vec3 diff = objCol - skyScene;
                            float dSq = dot(diff, diff);
                            if (dSq > bestDistSq)
                            {
                                bestDistSq = dSq;
                                bestObjScene = objCol;
                            }
                        }
                    }
                }

                if (bestDistSq >= 0.0)
                {
                    vec3 delta = skyScene - bestObjScene;
                    float deltaSq = dot(delta, delta);
                    float refSq = max(dot(skyScene, skyScene) + dot(bestObjScene, bestObjScene), 1e-12);
                    if (deltaSq > 4e-4 * refSq)
                    {
                        float proj = dot(scene.rgb - bestObjScene, delta) / deltaSq;
                        vec3 onSeg = bestObjScene + clamp(proj, 0.0, 1.0) * delta;
                        vec3 perpErr = scene.rgb - onSeg;
                        float colinear = 1.0 - smoothstep(0.015, 0.075, dot(perpErr, perpErr) / deltaSq);
                        float alphaSky = clamp(proj, 0.0, 1.0) * colinear;
                        if (alphaSky > 0.01)
                        {
                            vec3 fogScat = vec3(0.0);
                            float fogTrans = 1.0;
                            GE_HeightFogAtPixel(vUV, 0.0, fogScat, fogTrans);
                            float cT = clamp(skyCloud.a, 0.0, 1.0);
                            vec3 cR = max(skyCloud.rgb, vec3(0.0));
                            vec3 cloudedSky = skyScene * cT + (cR * fogTrans + fogScat * (1.0 - cT)) * preExp;
                            vec3 rgb = scene.rgb + alphaSky * (cloudedSky - skyScene);
                            oColor = vec4(max(rgb, vec3(0.0)), scene.a);
                            return;
                        }
                    }
                }
            }
        }
    }

    vec3 fogScattering = vec3(0.0);
    float fogTransmittance = 1.0;
    if (cloudTransmittance < 1.0 || dot(cloudRadiance, cloudRadiance) > 0.0)
        GE_HeightFogAtPixel(vUV, rawDepth, fogScattering, fogTransmittance);

    vec3 rgb = scene.rgb * cloudTransmittance +
               (cloudRadiance * fogTransmittance + fogScattering * (1.0 - cloudTransmittance)) * preExp;
    oColor = vec4(max(rgb, vec3(0.0)), scene.a);
}
