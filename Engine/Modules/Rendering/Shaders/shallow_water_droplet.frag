#version 450

// Provenance: Adapted from dxu/water-shader-lab (docs/spray.mjs,
// commit bf1067cab3e03102cfd21e085b76300ed6147f71) under the MIT License
// (Copyright (c) 2026 dxu).

#include "Includes/view_params.glsl"
#include "Includes/compat_profile.glsl"
#include "Includes/sky_composite.glsl"

#define GE_EXPOSURE_HISTORY_BINDING 9
#define GE_EXPOSURE_HISTORY_NAME ExposureHistory
#include "Includes/exposure_history.glsl"

layout(set = 0, binding = 0) uniform sampler2D uSceneColor;
layout(set = 0, binding = 1) uniform sampler2D uSkyBackdrop;

layout(set = 0, binding = 8, std140) uniform ShallowWaterParams
{
    mat4 MirrorViewProjRel;
    vec4 CenterYaw;
    vec4 ExtentsSin;
    vec4 GridShapeTime;
    vec4 Layers0;
    vec4 Layers1;
    vec4 Layers2;
    vec4 AbsorptionPad;
    vec4 HazeDarkPad;
    vec4 HazeLightPad;
    vec4 OpeningBluePad;
    vec4 BodyPosRadius;
    vec4 SunDir;
    vec4 SunColor;
    vec4 SkyHorizon;
    vec4 SkyZenith;
    vec4 Swells[3];
    vec4 Winter;
    vec4 WaveLightParams;
    vec4 PlanarParams;
} uSW;

layout(location = 0) in vec3 vPosRel;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in float vLustre;

layout(location = 0) out vec4 oColor;

vec3 SampleDropletEnvSky(vec3 dirWS, float viewExp)
{
    float mode = uSW.OpeningBluePad.w;
    if (mode > 1.5)
        return GE_TAP_LOD0(uSkyBackdrop, GE_SkyDirToHdriUv(dirWS)).rgb * viewExp;
    if (mode > 0.5)
        return GE_TAP_LOD0(uSkyBackdrop, GE_SkyDirToViewLutUv(dirWS)).rgb * viewExp;
    return mix(uSW.SkyHorizon.rgb * viewExp, uSW.SkyZenith.rgb * viewExp,
               pow(clamp(max(dirWS.y, 0.0), 0.0, 1.0), 0.65));
}

vec3 SoftCompressHighlights(vec3 col, float knee, float slope)
{
    vec3 excess = max(col - vec3(knee), vec3(0.0));
    return min(col, vec3(knee)) + excess / (vec3(1.0) + excess * slope);
}

void main()
{
    float preExp = max(GE_PreExposure(), 1.0e-6);
    float viewExp = max(GE_ResolveExposureScale(ge_exposureParams.x, int(ge_exposureParams.y), ExposureHistory.exposureScale), 1.0e-6);
    float toDisplay = viewExp / preExp;
    float fromDisplay = preExp / viewExp;
    float sprayLayer = uSW.Layers2.z;
    vec3 eye = normalize(ge_cameraPosRel.xyz - vPosRel);
    vec3 normal = normalize(vNormal);
    float facing = clamp(dot(eye, normal), 0.0, 1.0);
    vec3 bounce = reflect(-eye, normal);
    vec3 sun = normalize(uSW.SunDir.xyz);
    vec3 rim = vec3(0.026, 0.102, 0.089);
    float sky = smoothstep(0.06, 0.76, bounce.y);
    vec3 skySample = min(SampleDropletEnvSky(bounce, viewExp), vec3(1.5));
    vec3 reflectance = mix(rim, mix(vec3(0.35, 0.52, 0.64), skySample * 0.8, 0.7), sky);

    vec2 uv = clamp(gl_FragCoord.xy * ge_screenSize.zw, vec2(0.002), vec2(0.998));
    vec2 bend = (mat3(ge_viewRel) * normal).xy;
    vec3 behind = GE_TAP_LOD0(uSceneColor, clamp(uv - bend * 0.021, vec2(0.002), vec2(0.998))).rgb * toDisplay;
    vec3 liquid = mix(behind, vec3(0.008, 0.05, 0.047), 0.24);

    vec3 inside = refract(-eye, normal, 0.751);
    vec3 farSide = normal - 2.0 * dot(inside, normal) * normal;
    vec3 leaving = refract(inside, -farSide, 1.331);
    float transmitted = smoothstep(0.2, 0.82, leaving.y);
    float fresnel = 0.035 + 0.9 * pow(1.0 - facing, 4.0);
    float glintLayer = uSW.Layers2.x;
    float spot = pow(max(0.0, dot(bounce, sun)), 91.0);
    float glint = pow(max(0.0, dot(leaving, sun)), 20.0);

    vec3 color = mix(liquid * 0.88 + vec3(0.10, 0.20, 0.24) * transmitted, reflectance, fresnel);
    color += vec3(1.0, 0.94, 0.81) * (1.25 * spot + 0.52 * glint) * glintLayer;
    color += vec3(0.75, 0.90, 1.04) * (0.28 * pow(sky, 8.0) + 0.14 * pow(max(0.0, normal.y), 11.0));

    float alpha = clamp(vLustre * (0.73 + 0.23 * sky + 0.30 * glint + 0.50 * spot), 0.0, 0.96) * sprayLayer;
    vec3 finalDisplay = SoftCompressHighlights(max(color, vec3(0.0)), 1.15, 0.75);
    oColor = vec4(finalDisplay * fromDisplay, alpha);
}
