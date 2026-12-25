#version 450

// Provenance: Adapted from dxu/water-shader-lab (docs/spray.mjs,
// commit bf1067cab3e03102cfd21e085b76300ed6147f71) under the MIT License
// (Copyright (c) 2026 dxu).

#include "Includes/view_params.glsl"
#include "Includes/compat_profile.glsl"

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
} uSW;

layout(location = 0) in vec3 vPosRel;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in float vLustre;

layout(location = 0) out vec4 oColor;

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
    vec3 reflectance = mix(rim, vec3(0.43, 0.62, 0.75), sky);

    vec2 uv = clamp(gl_FragCoord.xy * ge_screenSize.zw, vec2(0.002), vec2(0.998));
    vec2 bend = (mat3(ge_viewRel) * normal).xy;
    vec3 behind = GE_TAP_LOD0(uSceneColor, clamp(uv - bend * 0.021, vec2(0.002), vec2(0.998))).rgb * toDisplay;
    vec3 liquid = mix(behind, vec3(0.008, 0.05, 0.047), 0.24);

    vec3 inside = refract(-eye, normal, 0.751);
    vec3 farSide = normal - 2.0 * dot(inside, normal) * normal;
    vec3 leaving = refract(inside, -farSide, 1.331);
    float transmitted = smoothstep(0.2, 0.82, leaving.y);
    float fresnel = 0.035 + 0.9 * pow(1.0 - facing, 4.0);
    float spot = pow(max(0.0, dot(bounce, sun)), 91.0);
    float glint = pow(max(0.0, dot(leaving, sun)), 20.0);

    vec3 color = mix(liquid * 0.88 + vec3(0.12, 0.24, 0.28) * transmitted, reflectance, fresnel);
    color += vec3(1.0, 0.94, 0.81) * (6.4 * spot + 1.04 * glint);
    color += vec3(0.88, 1.0, 1.14) * (0.47 * pow(sky, 8.0) + 0.22 * pow(max(0.0, normal.y), 11.0));

    float alpha = clamp(vLustre * (0.73 + 0.23 * sky + 0.35 * glint + 0.72 * spot), 0.0, 0.96) * sprayLayer;
    oColor = vec4(max(color, vec3(0.0)) * fromDisplay, alpha);
}
