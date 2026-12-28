#version 450

// Provenance: Adapted from dxu/water-shader-lab (docs/sheets.mjs,
// commit bf1067cab3e03102cfd21e085b76300ed6147f71) under the MIT License
// (Copyright (c) 2026 dxu).

#include "Includes/view_params.glsl"
#include "Includes/compat_profile.glsl"
#include "Includes/view_origin.glsl"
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
layout(location = 2) in vec3 vFilm;

layout(location = 0) out vec4 oColor;

vec3 SampleSheetEnvSky(vec3 dirWS, float viewExp)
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
    // Compute derivatives in uniform control flow before discard (WGSL/Metal compliance).
    float edge = min(vFilm.x, vFilm.y * 12.0);
    float width = max(0.015, fwidth(edge));
    vec2 g = vec2(GE_DFDX(edge), GE_DFDY(edge));
    if (edge <= 0.0)
        discard;

    float preExp = max(GE_PreExposure(), 1.0e-6);
    float viewExp = max(GE_ResolveExposureScale(ge_exposureParams.x, int(ge_exposureParams.y), ExposureHistory.exposureScale), 1.0e-6);
    float toDisplay = viewExp / preExp;
    float fromDisplay = preExp / viewExp;
    float sprayLayer = uSW.Layers2.z;
    float rim = 1.0 - smoothstep(0.025, 0.30 + width * 1.08, edge);

    vec3 eye = normalize(ge_cameraPosRel.xyz - vPosRel);
    vec3 normal = vNormal / max(0.002, length(vNormal));
    if (dot(normal, eye) < 0.0)
        normal = -normal;

    vec3 bevel = vec3(g / max(0.0001, length(g)), 0.0) * mat3(ge_viewRel);
    vec3 p = vPosRel + GE_ViewOrigin();
    vec3 wrinkle = sin(p.yzx * 126.0 + p.zxy * 37.0) + 0.53 * sin(p.zxy * 214.0 - p.xyz * 67.0);
    normal = normalize(normal + 0.166 * wrinkle - 1.33 * rim * bevel);

    float f = clamp(abs(dot(normal, eye)), 0.0, 1.0);
    vec3 ray = reflect(-eye, normal);
    vec3 skyCol = SampleSheetEnvSky(ray, viewExp);
    vec3 light = mix(vec3(0.007, 0.047, 0.044), min(vec3(1.6), skyCol * 0.72), smoothstep(-0.62, 0.12, ray.y));

    float bend = (0.038 + 0.052 * rim + 0.019 * (1.0 - f)) / (1.0 + 0.27 * vFilm.z);
    vec2 uv = clamp(gl_FragCoord.xy * ge_screenSize.zw, vec2(0.002), vec2(0.998));
    vec2 offset = (mat3(ge_viewRel) * normal).xy * bend;
    vec3 through = GE_TAP_LOD0(uSceneColor, clamp(uv - offset, vec2(0.002), vec2(0.998))).rgb * toDisplay;

    float sky = smoothstep(-0.17, 0.92, ray.y);
    light += vec3(0.24, 0.34, 0.40) * sky * sky;
    float fresnel = 0.09 + 0.73 * pow(1.0 - f, 2.9);
    vec3 color = mix(through * vec3(0.93, 1.0, 1.0) + vec3(0.002, 0.008, 0.009), light, fresnel + 0.15 * rim);

    float glintLayer = uSW.Layers2.x;
    vec3 sunDir = normalize(uSW.SunDir.xyz);
    float sun = max(0.0, dot(ray, sunDir));
    color += vec3(1.0, 0.9, 0.72) * (0.28 * pow(sun, 41.0) + 1.15 * pow(sun, 420.0)) * glintLayer;
    float facing = abs(dot(normal, sunDir));
    color += vec3(0.36, 0.56, 0.59) * (0.02 + 0.09 * facing * facing) * (0.34 + 0.66 * sky);
    color += vec3(0.65, 0.84, 0.92) * (0.24 * pow(sky, 5.0) + (0.05 + 0.30 * sky) * rim * rim);

    float alpha = mix(0.58, 0.93, min(1.0, fresnel + rim)) * smoothstep(0.0, width * 0.48, edge) * sprayLayer;
    vec3 finalDisplay = SoftCompressHighlights(max(color, vec3(0.0)), 1.15, 0.75);
    oColor = vec4(finalDisplay * fromDisplay, alpha);
}
