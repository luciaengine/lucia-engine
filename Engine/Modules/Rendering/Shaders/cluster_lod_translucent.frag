#version 450
#extension GL_GOOGLE_include_directive : require

#include "Includes/cluster_lod_vis_common.glsl"

struct ClusterLODVisMaterialGPU
{
    vec4 baseColorAndAlpha;
    vec4 emissiveAndRoughness;
    vec4 metallicAoAndFlags;
    vec4 uvScaleOffset;
    vec4 coatAndTransmission;
    vec4 sheenColorAndRoughness;
    vec4 subsurfaceColorAndThickness;
    uvec4 textureIndices;
};

layout(set = 0, binding = 0, std140) uniform CullViewBlock
{
    mat4 viewProj;
    vec4 frustumPlanes[6];
    vec4 cameraPosAndNear;
    vec4 viewportAndError;
    uvec4 candidateAndHzb;
    vec4 extraParams;
} uView;

layout(set = 0, binding = 5, std140) uniform ShadeParamsBlock
{
    vec4 sunDirAndIntensity;
    vec4 sunColorAndHasVsm;
    vec4 ambientSkyAndGround;
    uvec4 viewportAndMaterialCount;
} uShadeParams;

layout(std430, set = 0, binding = 6) readonly buffer MaterialsBlock
{
    ClusterLODVisMaterialGPU materials[];
} uMaterials;

layout(set = 0, binding = 7) uniform sampler2D uOpaqueDepth;

layout(location = 0) in vec3 vWorldPos;
layout(location = 1) in vec3 vWorldNormal;
layout(location = 2) in vec2 vUv;
layout(location = 3) flat in uint vMatIdx;

layout(location = 0) out vec4 oColor;

void main()
{
    const float opaqueDepth = texelFetch(uOpaqueDepth, ivec2(gl_FragCoord.xy), 0).r;
    if (opaqueDepth > 0.0 && gl_FragCoord.z < opaqueDepth)
        discard;

    const ClusterLODVisMaterialGPU mat = uMaterials.materials[vMatIdx];
    const vec3 N = normalize(gl_FrontFacing ? vWorldNormal : -vWorldNormal);
    vec3 V = uView.cameraPosAndNear.xyz - vWorldPos;
    const float vLen = length(V);
    V = (vLen > 1e-4) ? (V / vLen) : N;
    const vec3 L = normalize(uShadeParams.sunDirAndIntensity.xyz);
    const float NdotL = max(dot(N, L), 0.0);
    const float NdotV = max(dot(N, V), 1e-4);

    const vec3 albedo = max(mat.baseColorAndAlpha.rgb, vec3(0.0));
    const float roughness = clamp(mat.emissiveAndRoughness.w, 0.04, 1.0);
    const float metallic = clamp(mat.metallicAoAndFlags.x, 0.0, 1.0);
    const float ao = clamp(mat.metallicAoAndFlags.y, 0.0, 1.0);
    const float transmission = clamp(mat.coatAndTransmission.z, 0.0, 1.0);
    const float coatWeight = clamp(mat.coatAndTransmission.x, 0.0, 1.0);

    const vec3 F0 = mix(vec3(0.04), albedo, metallic);
    const vec3 H = normalize(V + L);
    const float NdotH = max(dot(N, H), 0.0);
    const float VdotH = max(dot(V, H), 0.0);
    const float a = roughness * roughness;
    const float a2 = a * a;
    const float denom = NdotH * NdotH * (a2 - 1.0) + 1.0;
    const float D = a2 / max(3.14159265 * denom * denom, 1e-5);
    const vec3 F = F0 + (1.0 - F0) * pow(clamp(1.0 - VdotH, 0.0, 1.0), 5.0);
    const float lambdaV = NdotL * sqrt(NdotV * NdotV * (1.0 - a2) + a2);
    const float lambdaL = NdotV * sqrt(NdotL * NdotL * (1.0 - a2) + a2);
    const float Vis = 0.5 / max(lambdaV + lambdaL, 1e-4);
    const vec3 sunRad = uShadeParams.sunColorAndHasVsm.rgb * uShadeParams.sunDirAndIntensity.w;
    vec3 direct = ((vec3(1.0) - F) * (1.0 - metallic) * albedo * 0.318309886 + F * (D * Vis)) * NdotL * sunRad;

    if (coatWeight > 1e-4 && NdotL > 0.0)
    {
        const float coatR = clamp(mat.coatAndTransmission.y, 0.04, 1.0);
        const float coatA2 = coatR * coatR * coatR * coatR;
        const float cd = NdotH * NdotH * (coatA2 - 1.0) + 1.0;
        const float cD = coatA2 / max(3.14159265 * cd * cd, 1e-5);
        const float cF = 0.04 + 0.96 * pow(clamp(1.0 - VdotH, 0.0, 1.0), 5.0);
        direct += vec3(coatWeight * cF * cD * 0.25 * NdotL) * sunRad;
    }

    const vec3 skyAmb = uShadeParams.ambientSkyAndGround.rgb;
    const vec3 ambient = mix(skyAmb * uShadeParams.ambientSkyAndGround.w, skyAmb, N.y * 0.5 + 0.5) * albedo * ao;
    const float fresnelAlpha = pow(clamp(1.0 - NdotV, 0.0, 1.0), 5.0) * transmission;
    const float alpha = clamp(mat.baseColorAndAlpha.a * (1.0 - 0.5 * transmission) + fresnelAlpha, 0.0, 1.0);
    oColor = vec4(direct + ambient + mat.emissiveAndRoughness.rgb, alpha);
}
