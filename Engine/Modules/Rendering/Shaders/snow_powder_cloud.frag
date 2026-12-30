#version 450
// Volumetric 3D raymarched snow powder cloud carved by tileable 3D Worley billows with
// dual-phase wind advection and multi-bounce Henyey-Greenstein scattering.
// Adapted from dxu/wobble-fx (snow/docs/powder/cloud.mjs, MIT License, Copyright (c) 2026 dxu).
// See THIRD_PARTY_NOTICES.md.
#include "Includes/snow_crystal.glsl"
#include "Includes/view_origin.glsl"

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;

layout(set = 0, binding = 0) uniform sampler3D uPowderVolume;  // R=density/4, G=sunTrans, B=skyTrans
layout(set = 0, binding = 1) uniform sampler3D uPowderBillows; // R=coarse Worley, G=fine Worley
layout(set = 0, binding = 2) uniform sampler2D uDepth;
layout(set = 0, binding = 3, std140) uniform ViewParamsBlock
{
#define GE_VP_MAT4(name) mat4 name;
#define GE_VP_VEC4(name) vec4 name;
#include "Includes/view_params_fields.glsl"
#undef GE_VP_VEC4
#undef GE_VP_MAT4
} ViewParams;
layout(set = 0, binding = 4, std140) uniform RainLightsBlock
{
    mat4 uLightVP;
    vec4 direction;
    vec4 color;
    vec4 ambient;
    vec4 uTimeParams;
    vec4 secondaryCount;
    vec4 secondaryDirs[3];
    vec4 secondaryColors[3];
#include "Includes/weather_wind_fields.glsl"
} RainLights;
layout(set = 0, binding = 5) uniform samplerCube ge_irradianceCube;
#define GE_ENV_DATA_BINDING 6
#include "Includes/env_data_ubo.glsl"
#include "Includes/sky_light.glsl"
#define GE_EXPOSURE_HISTORY_BINDING 7
#include "Includes/exposure_history.glsl"

layout(push_constant) uniform PowderPush
{
    vec4 gridCornerAge; // xyz = world corner, w = sim age seconds
    vec4 gridSizeSteps; // xyz = world extent, w = step count
    vec4 wind;          // xyz = wind velocity, w = opacity scale
} pc;

float Dither(vec2 px)
{
    return fract(52.9829189 * fract(dot(px, vec2(0.06711056, 0.00583715))));
}

float BillowBumps(vec3 p)
{
    return texture(uPowderBillows, p * 0.85).r * 0.42
         + texture(uPowderBillows, p * 2.10).g * 0.33
         + texture(uPowderBillows, p * 5.90).g * 0.25;
}

void main()
{
    vec2 ndc = vec2(vUV.x * 2.0 - 1.0, (1.0 - vUV.y) * 2.0 - 1.0);
    float rawDepth = texture(uDepth, vUV + ViewParams.ge_taaJitter.xy * vec2(0.5, -0.5)).r;
    vec4 farRel = ViewParams.ge_invProj * vec4(ndc, rawDepth > 0.000001 ? rawDepth : 0.0001, 1.0);
    farRel.xyz /= max(farRel.w, 1e-6);
    vec3 rayView = normalize(farRel.xyz);
    vec3 rayWS = normalize(transpose(mat3(ViewParams.ge_viewRel)) * rayView);
    vec3 origin = GE_ViewOriginOf(ViewParams.ge_renderOrigin);
    vec3 eyeWS = ViewParams.ge_cameraPosRel.xyz + origin;
    float reach = rawDepth > 0.000001 ? length(farRel.xyz) : 250.0;

    vec3 gridMin = pc.gridCornerAge.xyz;
    vec3 gridMax = gridMin + pc.gridSizeSteps.xyz;
    vec3 safeInvRay = 1.0 / mix(rayWS, sign(rayWS + vec3(1e-6)) * 1e-6, lessThan(abs(rayWS), vec3(1e-6)));
    vec3 t0 = (gridMin - eyeWS) * safeInvRay;
    vec3 t1 = (gridMax - eyeWS) * safeInvRay;
    vec3 tNear = min(t0, t1);
    vec3 tFar = max(t0, t1);
    float tStart = max(0.05, max(tNear.x, max(tNear.y, tNear.z)));
    float tEnd = min(reach, min(tFar.x, min(tFar.y, tFar.z)));
    if (tStart >= tEnd)
        discard;

    const float kThick = 9.0;
    float steps = max(16.0, pc.gridSizeSteps.w);
    float strideBase = max(0.14, (tEnd - tStart) / steps);
    float t = tStart + strideBase * Dither(gl_FragCoord.xy);

    vec3 sunDir = dot(RainLights.direction.xyz, RainLights.direction.xyz) > 1e-6
                ? -normalize(RainLights.direction.xyz)
                : vec3(0.0, 1.0, 0.0);
    float cosTheta = dot(rayWS, sunDir);
    vec3 sunBase = max(RainLights.color.rgb, vec3(0.0)) * RainLights.direction.w;
    vec3 sunshine = mix(sunBase, vec3(dot(sunBase, vec3(0.3333))), 0.30) * 0.25;
    vec3 skyIrr = max(GE_SkyLightIrradiance(GE_SkyLightAt(eyeWS), vec3(0.0, 0.8, 0.0), 0.0), vec3(0.0)) * 0.85
                + max(RainLights.ambient.rgb * RainLights.ambient.w, vec3(0.0)) * 0.35;

    // Two offset billow phases riding the wind (crossfade prevents UV stretch artifacts).
    const float kTurnSec = 0.75;
    vec2 turns = fract(vec2(pc.gridCornerAge.w / kTurnSec) + vec2(0.0, 0.5));
    vec2 part = 1.0 - abs(turns * 2.0 - 1.0);
    float partNorm = max(length(part), 1e-4);
    vec3 driftA = pc.wind.xyz * (turns.x * kTurnSec * 0.45);
    vec3 driftB = pc.wind.xyz * (turns.y * kTurnSec * 0.45);

    vec3 lightAccum = vec3(0.0);
    float clear = 1.0;
    vec3 invSize = 1.0 / max(pc.gridSizeSteps.xyz, vec3(1e-4));

    for (int i = 0; i < 64 && t < tEnd && clear > 0.02; ++i)
    {
        vec3 p = eyeWS + rayWS * t;
        vec3 uvw = (p - gridMin) * invSize;
        vec3 vol = textureLod(uPowderVolume, uvw, 0.0).rgb;
        float baseDensity = vol.r * 4.0;
        vec3 insideEdge = min(p - gridMin, gridMax - p);
        baseDensity *= smoothstep(0.0, 0.55, min(insideEdge.x, insideEdge.z))
                     * smoothstep(0.0, 0.35, insideEdge.y);

        float stride = baseDensity > 0.008 ? strideBase : strideBase * 1.85;
        if (baseDensity > 0.008)
        {
            vec3 a = p + 0.43 - driftA;
            vec3 b = p + 0.43 - driftB;
            float shape = 0.40 + (dot(part, vec2(BillowBumps(a), BillowBumps(b))) - 0.40) / partNorm;
            float keptShape = clamp(0.5 + (shape - 0.40) * 3.3, 0.04, 1.0);
            float dense = clamp((baseDensity - (1.0 - keptShape) * 0.80) / keptShape, 0.0, 4.0)
                        * smoothstep(0.0, 0.10, baseDensity);
            if (dense > 0.003)
            {
                float folds = max(0.0, BillowBumps((part.x > part.y ? a : b) + sunDir * 0.07) - 0.30)
                            * min(1.0, baseDensity) * 2.4;
                float through = max(1e-4, vol.g) * exp(-folds * kThick * 0.22);
                float multiScatter = 0.0;
                float bounce = 1.0;
                float strength = 0.25;
                for (int k = 0; k < 4; ++k)
                {
                    float phase = mix(GE_SnowHenyeyGreenstein(cosTheta, 0.74 * bounce),
                                      GE_SnowHenyeyGreenstein(cosTheta, -0.20 * bounce), 0.24);
                    multiScatter += strength * min(5.5, phase) * pow(through, bounce);
                    bounce *= 0.42;
                    strength *= 0.62;
                }
                float kept = exp(-dense * kThick * stride * pc.wind.w);
                lightAccum += clear * (1.0 - kept) * (sunshine * multiScatter + skyIrr * mix(1.05, 1.65, vol.b));
                clear *= kept;
            }
        }
        t += stride;
    }

    float coverage = clamp(1.0 - clear, 0.0, 0.96);
    if (coverage <= 0.002)
        discard;
    // Output premultiplied scattering with coverage alpha (compatible with One / OneMinusSrcAlpha blend).
    oColor = vec4(lightAccum * GE_PreExposure(), coverage);
}
