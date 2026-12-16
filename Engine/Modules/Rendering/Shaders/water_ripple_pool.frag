#version 450

// Physically-motivated shallow-water pool surface shading driven by WaterRippleSimulation's
// RGBA8_UNORM normal+height texture: Fresnel sky reflection, Blinn-Phong sun glints, crest foam,
// shallow absorption tint, and smooth UV border feathering.

#include "Includes/view_params.glsl"

layout(set = 0, binding = 0) uniform sampler2D uRippleMap;

layout(push_constant) uniform WaterRipplePoolPC
{
    vec4 boundsXZ;    // xy = minXZ, zw = spanXZ
    vec4 waterParams; // x = waterY, y = maxAmplitude, z = normalStrength, w = gridDivisions
    vec4 sunDirInt;   // xyz = normalized sun direction toward light, w = sun intensity
    vec4 tintAndFade; // rgb = shallow water tint, a = edgeFadeUV
} pc;

layout(location = 0) in vec2 vUv;
layout(location = 1) in vec3 vPosRel;
layout(location = 2) in float vHeight;

layout(location = 0) out vec4 oColor;

void main()
{
    vec4 rippleTex = texture(uRippleMap, vUv);
    vec3 rawNormal = rippleTex.rgb * 2.0 - 1.0;
    float nLen = length(rawNormal);
    vec3 N = (nLen > 1e-4) ? (rawNormal / nLen) : vec3(0.0, 1.0, 0.0);

    float edgeFade = max(pc.tintAndFade.a, 1e-3);
    vec2 edge = smoothstep(vec2(0.0), vec2(edgeFade), vUv) *
                smoothstep(vec2(0.0), vec2(edgeFade), 1.0 - vUv);
    float edgeMask = edge.x * edge.y;
    N = normalize(mix(vec3(0.0, 1.0, 0.0), N, edgeMask));

    vec3 V = normalize(ge_cameraPosRel.xyz - vPosRel);
    float ndotv = clamp(dot(N, V), 0.0, 1.0);
    // Physical water IOR ~= 1.333 -> F0 ~= 0.02
    float fresnel = 0.02 + 0.98 * pow(1.0 - ndotv, 5.0);

    vec3 R = reflect(-V, N);
    float skyGrad = clamp(R.y * 0.5 + 0.5, 0.0, 1.0);
    vec3 skyHorizon = vec3(0.58, 0.72, 0.86);
    vec3 skyZenith = vec3(0.16, 0.38, 0.72);
    vec3 envRefl = mix(skyHorizon, skyZenith, pow(skyGrad, 0.65));

    vec3 L = normalize(pc.sunDirInt.xyz);
    float ndotl = max(dot(N, L), 0.0);
    vec3 H = normalize(L + V);
    float spec = pow(max(dot(N, H), 0.0), 192.0) * max(pc.sunDirInt.w, 0.0);

    // Subtle diffuse & crest highlight so ripple wavefronts read clearly under grazing or overhead light.
    float slope = clamp(1.0 - N.y, 0.0, 1.0);
    vec3 waterBody = pc.tintAndFade.rgb * (0.35 + 0.65 * ndotl);
    vec3 color = mix(waterBody, envRefl, clamp(fresnel * 1.15 + slope * 0.35, 0.0, 1.0));
    color += vec3(1.0, 0.97, 0.92) * spec;
    color += vec3(0.85, 0.92, 0.98) * smoothstep(0.12, 0.45, slope) * 0.25;

    float alpha = clamp(mix(0.62, 0.94, fresnel) + slope * 0.15, 0.0, 0.98) * edgeMask;
    oColor = vec4(color, alpha);
}
