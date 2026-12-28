#version 450
// Near-lens 3D faceted ice crystal shading with sky Fresnel reflection, sun facet flash,
// and prismatic cosine palette iridescence. Adapted from dxu/wobble-fx (snow/docs/snow/stars.mjs,
// MIT License, Copyright (c) 2026 dxu). See THIRD_PARTY_NOTICES.md.
#include "Includes/rain_streak_params.glsl"

layout(location = 0) in vec3 vPosRel;
layout(location = 1) flat in float vLuck;
layout(location = 2) flat in float vBright;
layout(location = 3) flat in float vFade;
layout(location = 0) out vec4 oColor;

layout(set = 0, binding = 1) uniform sampler2D uDepth;
layout(set = 0, binding = 5) uniform samplerCube ge_irradianceCube;
#define GE_ENV_DATA_BINDING 6
#include "Includes/env_data_ubo.glsl"
#include "Includes/sky_light.glsl"
#include "Includes/view_origin.glsl"
#define GE_EXPOSURE_HISTORY_BINDING 7
#include "Includes/exposure_history.glsl"

void main()
{
    if (vFade <= 0.004)
        discard;

    vec2 uv = gl_FragCoord.xy / max(vec2(textureSize(uDepth, 0)), vec2(1.0));
    vec2 depthUv = uv + ViewParams.ge_taaJitter.xy * vec2(0.5, -0.5);
    float depth = texture(uDepth, depthUv).r;
    if (depth > 0.000001)
    {
        vec2 ndc = vec2(depthUv.x * 2.0 - 1.0, 1.0 - depthUv.y * 2.0);
        vec4 sceneView = ViewParams.ge_invProj * vec4(ndc, depth, 1.0);
        float sceneDist = abs(sceneView.z / max(abs(sceneView.w), 1e-7));
        float crystalDist = abs((ViewParams.ge_viewRel * vec4(vPosRel, 1.0)).z);
        if (crystalDist > sceneDist + 0.05)
            discard;
    }

    vec3 n = normalize(cross(dFdx(vPosRel), dFdy(vPosRel)) + vec3(0.0, 1e-6, 0.0));
    vec3 toEye = normalize(ViewParams.ge_cameraPosRel.xyz - vPosRel);
    if (dot(n, toEye) < 0.0)
        n = -n;

    vec3 sunToward = dot(RainLights.direction.xyz, RainLights.direction.xyz) > 1e-6
                   ? -normalize(RainLights.direction.xyz)
                   : vec3(0.0, 1.0, 0.0);
    vec3 sunColor = max(RainLights.color.rgb, vec3(0.0)) * RainLights.direction.w;
    vec3 positionWS = vPosRel + GE_ViewOriginOf(ViewParams.ge_renderOrigin);

    float slant = pow(max(0.0, 1.0 - abs(dot(n, toEye))), 2.5);
    float flash = pow(max(0.0, dot(reflect(-toEye, n), sunToward)), 180.0);
    float onward = pow(max(0.0, dot(-toEye, sunToward)), 3.0);
    vec3 mirrored = reflect(-toEye, vec3(n.x, abs(n.y), n.z));
    mirrored.y = max(mirrored.y, 0.25);

    vec3 skyIrr = max(GE_SkyLightIrradiance(GE_SkyLightAt(positionWS), normalize(mirrored), 0.0), vec3(0.0));
    vec3 color = sunColor * (0.06 + 0.65 * abs(dot(n, sunToward)) + 0.45 * onward) * 0.22
               + skyIrr * (0.85 + 0.9 * slant)
               + max(RainLights.ambient.rgb * RainLights.ambient.w, vec3(0.0)) * 0.25;
    vec3 prism = mix(vec3(1.0), 0.5 + 0.5 * cos(6.2831853 * (vBright * 3.0 + vec3(0.0, 0.33, 0.67))), 0.35);
    color += sunColor * flash * (0.9 + 5.5 * RainLights.uSnowOptics.y) * prism * 0.45;

    float alpha = clamp((0.32 + 0.48 * slant + flash + 0.22 * vBright) * vFade, 0.0, 0.95);
    oColor = vec4(color * (0.66 + 0.55 * vBright) * GE_PreExposure() * alpha, 0.0);
}
