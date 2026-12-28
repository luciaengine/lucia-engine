#define GE_SPECULAR_AA_FLOOR_ONLY
#include "Includes/specular_aa.glsl"
#include "Includes/vis_buffer_derivatives.glsl"
#include "Includes/prepass_receiver_mask.glsl"
#include "Includes/cluster_lod_vis_common.glsl"
#include "Includes/cluster_lod_meshlet_decode.glsl"
#define GE_VIEW_PARAMS_BINDING 18
#include "Includes/view_params.glsl"
#ifdef GE_CLOD_BINDLESS_TEXTURES
#include "Includes/bindless_textures.glsl"
#endif

struct GE_VisLightPacked
{
#include "Includes/light_packed_fields.glsl"
};

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

struct ClusterLODVisMaterialGPU
{
    vec4 baseColorAndAlpha;
    vec4 emissiveAndRoughness;
    vec4 metallicAoAndFlags;
    vec4 uvScaleOffset;
    vec4 coatAndTransmission;       // x=coatWeight, y=coatRoughness, z=transmissionWeight, w=coatIor
    vec4 sheenColorAndRoughness;    // rgb=sheenColor, w=sheenRoughness
    vec4 subsurfaceColorAndThickness; // rgb=subsurfaceColor, w=thickness
    uvec4 textureIndices; // x = albedoTexIdx, y = normalTexIdx, z = metallicRoughnessTexIdx, w = samplerPresetIdx | (flags << 8)
};

struct GE_ClodSpotShadowData
{
    mat4 spotShadowVP;
    vec4 spotShadowParams;  // x=enabled, y=cluster-light index, z=depthBias, w=normalBias
    vec4 spotShadowParams2; // x=resolution, y=near, z=far, w=unused
};

struct GE_ClodPointShadowSlot
{
    mat4 pointShadowVP[6];
    vec4 pointShadowParams;  // x=enabled, y=baseLayer, z=depthBias, w=normalBias
    vec4 pointShadowParams2; // x=tileResolution, y=near, z=far, w=tileScale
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

layout(set = 0, binding = 1, std140) uniform ShadeParamsBlock
{
    vec4 sunDirAndIntensity;
    vec4 sunColorAndHasVsm;
    vec4 ambientSkyAndGround;
    uvec4 viewportAndMaterialCount; // xy = extent, z = materialCount, w = useBindlessTextures
} uShadeParams;

layout(std430, set = 0, binding = 2) readonly buffer InstancesBlock
{
    ClusterLODInstanceGPU instances[];
} uInstances;

layout(std430, set = 0, binding = 3) readonly buffer ClustersBlock
{
    ClusterLODClusterGPU clusters[];
} uClusters;

layout(std430, set = 0, binding = 4) readonly buffer VerticesBlock
{
    ClusterLODVertexGPU vertices[];
} uVertices;

layout(std430, set = 0, binding = 5) readonly buffer IndicesBlock
{
    uint indices[];
} uIndices;

layout(std430, set = 0, binding = 6) readonly buffer VisibleInBlock
{
    ClusterLODVisibleClusterGPU visible[];
} uVisible;

layout(std430, set = 0, binding = 7) readonly buffer VisBufferBlock
{
    uint visData[];
} uVis;

layout(std430, set = 0, binding = 8) readonly buffer MaterialsBlock
{
    ClusterLODVisMaterialGPU materials[];
} uMaterials;

layout(std430, set = 0, binding = 9) readonly buffer TileListBlock
{
    uvec4 tiles[];
} uTiles;

layout(set = 0, binding = 10) uniform usampler2D uVirtualShadowMask;
layout(set = 0, binding = 11, rgba16f) uniform writeonly image2D oShadedColor;
layout(set = 0, binding = 12, r32f) uniform writeonly image2D oDepth;
layout(set = 0, binding = 13, rgba16f) uniform writeonly image2D oNormalRoughness;

layout(std430, set = 0, binding = 14) readonly buffer LightIndexBuffer
{
    uint ge_lightIndices[];
};

layout(std430, set = 0, binding = 15) readonly buffer ClusterBuffer
{
    uvec4 ge_clusterHeader;
    uvec2 ge_clusters[];
};

layout(set = 0, binding = 16, std140) uniform ClusterParams
{
    uvec4 ge_clusterParams0;
};

layout(std430, set = 0, binding = 17) readonly buffer LightBuffer
{
    uvec4 ge_lightHeader;
    GE_VisLightPacked ge_lights[];
};

layout(set = 0, binding = 19) uniform samplerCube uIblIrradiance;
layout(set = 0, binding = 20) uniform sampler2D uDdgiIrradiance;
layout(set = 0, binding = 23) uniform samplerCube uIblPrefilter;
layout(set = 0, binding = 24) uniform sampler2D uIblBrdfLut;

layout(std430, set = 0, binding = 21) readonly buffer CompressedDescBlock
{
    GE_CompressedMeshletDescriptor compDescs[];
};

layout(std430, set = 0, binding = 22) readonly buffer CompressedWordsBlock
{
    uint compWords[];
};

layout(set = 0, binding = 25, std140) uniform SpotShadowDataBlock
{
    GE_ClodSpotShadowData uSpotShadow;
};

layout(set = 0, binding = 26) uniform sampler2D uSpotShadowMap;

layout(std430, set = 0, binding = 27) readonly buffer PointShadowDataBlock
{
    GE_ClodPointShadowSlot uPointShadowSlots[];
};

layout(set = 0, binding = 28) uniform sampler2DArray uPointShadowMap;
layout(set = 0, binding = 29) uniform sampler2D uWrcIrradiance;
layout(set = 0, binding = 30) uniform sampler2D uRestirDirect;
layout(set = 0, binding = 31) uniform sampler2D uRestirSpecular;

float GE_VisSampleSpotShadow(uint lightIndex, vec3 worldPos, vec3 worldN)
{
    if (uSpotShadow.spotShadowParams.x < 0.5 || uint(max(uSpotShadow.spotShadowParams.y, 0.0) + 0.5) != lightIndex)
        return 1.0;
    const vec3 biasedPos = worldPos + worldN * uSpotShadow.spotShadowParams.w;
    const vec4 clip = uSpotShadow.spotShadowVP * vec4(biasedPos, 1.0);
    if (clip.w <= 1e-4)
        return 1.0;
    const vec3 ndc = clip.xyz / clip.w;
    const vec2 uv = vec2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0 || ndc.z < 0.0 || ndc.z > 1.0)
        return 1.0;
    const float mapDepth = textureLod(uSpotShadowMap, uv, 0.0).r;
    return (ndc.z + uSpotShadow.spotShadowParams.z >= mapDepth) ? 1.0 : 0.0;
}

float GE_VisSamplePointShadow(int slot, vec3 lightPos, vec3 worldPos, vec3 worldN)
{
    if (slot < 0 || slot >= int(uPointShadowSlots.length()))
        return 1.0;
    const GE_ClodPointShadowSlot ps = uPointShadowSlots[slot];
    if (ps.pointShadowParams.x < 0.5)
        return 1.0;
    const vec3 toFrag = worldPos - lightPos;
    const vec3 a = abs(toFrag);
    uint face = 0u;
    if (a.x >= a.y && a.x >= a.z)
        face = (toFrag.x >= 0.0) ? 0u : 1u;
    else if (a.y >= a.x && a.y >= a.z)
        face = (toFrag.y >= 0.0) ? 2u : 3u;
    else
        face = (toFrag.z >= 0.0) ? 4u : 5u;
    const vec3 biasedPos = worldPos + worldN * ps.pointShadowParams.w;
    const vec4 clip = ps.pointShadowVP[face] * vec4(biasedPos, 1.0);
    if (clip.w <= 1e-4)
        return 1.0;
    const vec3 ndc = clip.xyz / clip.w;
    const vec2 uv = vec2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0 || ndc.z < 0.0 || ndc.z > 1.0)
        return 1.0;
    const float layer = ps.pointShadowParams.y + float(face);
    const float mapDepth = textureLod(uPointShadowMap, vec3(uv, layer), 0.0).r;
    return (ndc.z + ps.pointShadowParams.z >= mapDepth) ? 1.0 : 0.0;
}

vec3 GE_VisEvalExtendedLayers(ClusterLODVisMaterialGPU mat, vec3 albedo, vec3 worldN, vec3 V, vec3 L, float NdotL)
{
    vec3 extra = vec3(0.0);
    const float NdotV = max(dot(worldN, V), 1e-4);
    const vec3 H = normalize(V + L);
    const float NdotH = max(dot(worldN, H), 0.0);
    const float VdotH = max(dot(V, H), 0.0);

    // Clearcoat GGX lobe + coat darkening approximation.
    const float coatWeight = clamp(mat.coatAndTransmission.x, 0.0, 1.0);
    if (coatWeight > 1e-4 && NdotL > 0.0)
    {
        const float coatR = clamp(mat.coatAndTransmission.y, 0.04, 1.0);
        const float coatA2 = coatR * coatR * coatR * coatR;
        const float denom = NdotH * NdotH * (coatA2 - 1.0) + 1.0;
        const float D = coatA2 / max(3.14159265 * denom * denom, 1e-5);
        const float coatIor = max(mat.coatAndTransmission.w, 1.0);
        const float f0Coat = pow((coatIor - 1.0) / (coatIor + 1.0), 2.0);
        const float Fc = f0Coat + (1.0 - f0Coat) * pow(clamp(1.0 - VdotH, 0.0, 1.0), 5.0);
        const float lambdaV = NdotL * sqrt(NdotV * NdotV * (1.0 - coatA2) + coatA2);
        const float lambdaL = NdotV * sqrt(NdotL * NdotL * (1.0 - coatA2) + coatA2);
        const float Vis = 0.5 / max(lambdaV + lambdaL, 1e-4);
        extra += vec3(coatWeight * Fc * D * Vis * NdotL);
    }

    // Charlie sheen grazing retro-reflection lobe.
    const vec3 sheenColor = max(mat.sheenColorAndRoughness.rgb, vec3(0.0));
    if (dot(sheenColor, sheenColor) > 1e-6 && NdotL > 0.0)
    {
        const float sheenR = clamp(mat.sheenColorAndRoughness.w, 0.04, 1.0);
        const float invR = 1.0 / sheenR;
        const float sin2h = max(1.0 - NdotH * NdotH, 1e-4);
        const float D = (2.0 + invR) * pow(sin2h, 0.5 * invR) / (2.0 * 3.14159265);
        const float Vis = 1.0 / max(4.0 * (NdotL + NdotV - NdotL * NdotV), 1e-4);
        extra += sheenColor * (D * Vis * NdotL);
    }

    // Subsurface wrap + back-lit transmission approximation.
    const vec3 sssColor = max(mat.subsurfaceColorAndThickness.rgb, vec3(0.0));
    const float thickness = max(mat.subsurfaceColorAndThickness.w, 0.0);
    if (thickness > 1e-4 && dot(sssColor, sssColor) > 1e-6)
    {
        const float back = pow(clamp(dot(V, -L), 0.0, 1.0), 3.0);
        const float wrap = clamp((dot(worldN, L) + 0.5) / 1.5, 0.0, 1.0);
        extra += sssColor * albedo * ((back * 0.65 + wrap * 0.25) * thickness * 0.318309886);
    }
    return extra;
}

float GE_VisSmoothRangeAttenuation(float dist, float range)
{
    float distNorm = dist / max(range, 0.001);
    float attenuation = max(1.0 - distNorm * distNorm, 0.0);
    return attenuation * attenuation;
}

float GE_VisLocalLightAttenuation(float dist, float range, float decay, float falloffMode)
{
    uint mode = uint(clamp(floor(falloffMode + 0.5), 0.0, 3.0));
    if (mode == 1u)
        return max(1.0 - dist / max(range, 0.001), 0.0);
    float rangeAtten = GE_VisSmoothRangeAttenuation(dist, range);
    if (mode == 2u)
        return rangeAtten;
    float safeDist = max(dist, 1.0);
    if (mode == 3u)
    {
        if (decay > 0.01)
            rangeAtten /= pow(safeDist, decay * 0.5);
        return rangeAtten;
    }
    return rangeAtten / (safeDist * safeDist);
}

vec3 GE_VisEvalGGX(vec3 albedo, float metallic, float alpha2, vec3 F0, vec3 worldN, vec3 V, vec3 L)
{
    const float NdotL = max(dot(worldN, L), 0.0);
    if (NdotL <= 0.0)
        return vec3(0.0);
    const float NdotV = max(dot(worldN, V), 1e-4);
    const vec3 H = normalize(V + L);
    const float NdotH = max(dot(worldN, H), 0.0);
    const float VdotH = max(dot(V, H), 0.0);

    const float denom = NdotH * NdotH * (alpha2 - 1.0) + 1.0;
    const float D = alpha2 / max(3.14159265 * denom * denom, 1e-5);
    const float lambdaV = NdotL * sqrt(NdotV * NdotV * (1.0 - alpha2) + alpha2);
    const float lambdaL = NdotV * sqrt(NdotL * NdotL * (1.0 - alpha2) + alpha2);
    const float Vis = 0.5 / max(lambdaV + lambdaL, 1e-4);

    const vec3 F = F0 + (1.0 - F0) * pow(clamp(1.0 - VdotH, 0.0, 1.0), 5.0);
    const vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);
    return (kD * albedo * 0.318309886 + F * (D * Vis)) * NdotL;
}

#ifdef GE_CLOD_BINDLESS_TEXTURES
vec3 GE_VisPerturbNormal(vec3 N, vec3 dPdx, vec3 dPdy, vec2 dUvDx, vec2 dUvDy, vec3 mapN)
{
    const vec3 dp2perp = cross(dPdy, N);
    const vec3 dp1perp = cross(N, dPdx);
    vec3 T = dp2perp * dUvDx.x + dp1perp * dUvDy.x;
    vec3 B = dp2perp * dUvDx.y + dp1perp * dUvDy.y;
    const float maxTB = max(dot(T, T), dot(B, B));
    if (maxTB <= 1e-12)
        return N;
    const float invMax = inversesqrt(maxTB);
    T *= invMax;
    B *= invMax;
    return normalize(T * mapN.x + B * mapN.y + N * mapN.z);
}
#endif

void main()
{
    const uvec4 tile = uTiles.tiles[gl_WorkGroupID.x];
    const ivec2 pixel = ivec2(tile.xy * 8u + gl_LocalInvocationID.xy);
    const uint width = uShadeParams.viewportAndMaterialCount.x;
    const uint height = uShadeParams.viewportAndMaterialCount.y;
    if (pixel.x >= int(width) || pixel.y >= int(height))
        return;

    const uint pixelCount = width * height;
    const uint px = uint(pixel.y) * width + uint(pixel.x);
    const uint depthBits = uVis.visData[px];
    const uint visId = uVis.visData[pixelCount + px];
    if (visId == 0u || depthBits == 0u)
        return;

    const uint visClusterIdx = GE_UnpackVisCluster(visId);
    const uint triIdx = GE_UnpackVisTri(visId);
    const ClusterLODVisibleClusterGPU entry = uVisible.visible[visClusterIdx];
    const ClusterLODInstanceGPU inst = uInstances.instances[entry.instanceIndex];
    const ClusterLODClusterGPU cluster = uClusters.clusters[entry.clusterIndex];

    vec3 p0Obj, p1Obj, p2Obj;
    vec3 n0Obj, n1Obj, n2Obj;
    vec2 uv0, uv1, uv2;
    if (((floatBitsToUint(uView.extraParams.z) & GE_CLOD_VIEW_FLAG_COMPRESSED) != 0u) &&
        !GE_InstSkinned(inst.boundsScaleFlags.y))
    {
        const GE_CompressedMeshletDescriptor cd = compDescs[entry.clusterIndex];
        uint i0, i1, i2;
        GE_CLOD_DECODE_TRIANGLE(compWords, cd, triIdx, i0, i1, i2);
        GE_CLOD_DECODE_VERTEX(compWords, cd, i0, p0Obj, n0Obj, uv0);
        GE_CLOD_DECODE_VERTEX(compWords, cd, i1, p1Obj, n1Obj, uv1);
        GE_CLOD_DECODE_VERTEX(compWords, cd, i2, p2Obj, n2Obj, uv2);
    }
    else
    {
        const uint idxBase = cluster.geomRange.z + triIdx * 3u;
        const uint vBase = cluster.geomRange.x;
        const ClusterLODVertexGPU v0 = uVertices.vertices[vBase + uIndices.indices[idxBase + 0u]];
        const ClusterLODVertexGPU v1 = uVertices.vertices[vBase + uIndices.indices[idxBase + 1u]];
        const ClusterLODVertexGPU v2 = uVertices.vertices[vBase + uIndices.indices[idxBase + 2u]];
        p0Obj = v0.posU.xyz; p1Obj = v1.posU.xyz; p2Obj = v2.posU.xyz;
        n0Obj = v0.normalV.xyz; n1Obj = v1.normalV.xyz; n2Obj = v2.normalV.xyz;
        uv0 = vec2(v0.posU.w, v0.normalV.w);
        uv1 = vec2(v1.posU.w, v1.normalV.w);
        uv2 = vec2(v2.posU.w, v2.normalV.w);
    }

    const vec4 wPos0 = inst.modelMatrix * vec4(p0Obj, 1.0);
    const vec4 wPos1 = inst.modelMatrix * vec4(p1Obj, 1.0);
    const vec4 wPos2 = inst.modelMatrix * vec4(p2Obj, 1.0);
    const vec4 c0 = uView.viewProj * wPos0;
    const vec4 c1 = uView.viewProj * wPos1;
    const vec4 c2 = uView.viewProj * wPos2;

    const vec2 viewport = vec2(float(width), float(height));
    const GE_VisBarycentrics bary = GE_VisComputeBarycentricsAndDerivatives(c0, c1, c2, viewport, vec2(pixel) + 0.5);

    const vec3 worldPos = wPos0.xyz * bary.b.x + wPos1.xyz * bary.b.y + wPos2.xyz * bary.b.z;
    const mat3 normalMat = transpose(inverse(mat3(inst.modelMatrix)));
    const vec3 wN0 = normalMat * n0Obj;
    const vec3 wN1 = normalMat * n1Obj;
    const vec3 wN2 = normalMat * n2Obj;
    const vec3 rawWorldN = wN0 * bary.b.x + wN1 * bary.b.y + wN2 * bary.b.z;
    const float rawWorldNLen = max(length(rawWorldN), 1e-5);
    vec3 worldN = rawWorldN / rawWorldNLen;
    const vec3 dRawNdx = wN0 * bary.dbdx.x + wN1 * bary.dbdx.y + wN2 * bary.dbdx.z;
    const vec3 dRawNdy = wN0 * bary.dbdy.x + wN1 * bary.dbdy.y + wN2 * bary.dbdy.z;
    const vec3 dNdx = (dRawNdx - worldN * dot(worldN, dRawNdx)) / rawWorldNLen;
    const vec3 dNdy = (dRawNdy - worldN * dot(worldN, dRawNdy)) / rawWorldNLen;

    const uint matCount = max(uShadeParams.viewportAndMaterialCount.z, 1u);
    const uint matIdx = min(entry.reserved, matCount - 1u);
    const ClusterLODVisMaterialGPU mat = uMaterials.materials[matIdx];
    const uint shadeFlags = uShadeParams.viewportAndMaterialCount.w;
    const uint matFlags = mat.textureIndices.w >> 8u;
    const uint samplerIdx = mat.textureIndices.w & 0xFFu;

    float roughness = clamp(mat.emissiveAndRoughness.w, 0.04, 1.0);
    float metallic = clamp(mat.metallicAoAndFlags.x, 0.0, 1.0);
    const float ao = clamp(mat.metallicAoAndFlags.y, 0.0, 1.0);
    const float alphaCutoff = mat.metallicAoAndFlags.z;
    float alpha = mat.baseColorAndAlpha.a;
    vec3 albedo = max(mat.baseColorAndAlpha.rgb, vec3(0.0));

    const vec2 rawUv = uv0 * bary.b.x + uv1 * bary.b.y + uv2 * bary.b.z;
    const vec2 rawDUvDx = uv0 * bary.dbdx.x + uv1 * bary.dbdx.y + uv2 * bary.dbdx.z;
    const vec2 rawDUvDy = uv0 * bary.dbdy.x + uv1 * bary.dbdy.y + uv2 * bary.dbdy.z;
    const vec2 uv = rawUv * mat.uvScaleOffset.xy + mat.uvScaleOffset.zw;
    const vec2 dUvDx = rawDUvDx * mat.uvScaleOffset.xy;
    const vec2 dUvDy = rawDUvDy * mat.uvScaleOffset.xy;

#ifdef GE_CLOD_BINDLESS_TEXTURES
    if ((shadeFlags & GE_CLOD_SHADE_FLAG_BINDLESS) != 0u)
    {
        if (mat.textureIndices.x != 0xFFFFFFFFu)
        {
            const vec4 texAlbedo = textureGrad(GE_BTEX(mat.textureIndices.x, samplerIdx), uv, dUvDx, dUvDy);
            albedo *= max(texAlbedo.rgb, vec3(0.0));
            alpha *= texAlbedo.a;
        }
        if (mat.textureIndices.y != 0xFFFFFFFFu)
        {
            const vec3 dPdx = wPos0.xyz * bary.dbdx.x + wPos1.xyz * bary.dbdx.y + wPos2.xyz * bary.dbdx.z;
            const vec3 dPdy = wPos0.xyz * bary.dbdy.x + wPos1.xyz * bary.dbdy.y + wPos2.xyz * bary.dbdy.z;
            const vec3 mapN = textureGrad(GE_BTEX(mat.textureIndices.y, samplerIdx), uv, dUvDx, dUvDy).xyz * 2.0 - 1.0;
            worldN = GE_VisPerturbNormal(worldN, dPdx, dPdy, dUvDx, dUvDy, mapN);
        }
        if (mat.textureIndices.z != 0xFFFFFFFFu)
        {
            const vec4 mr = textureGrad(GE_BTEX(mat.textureIndices.z, samplerIdx), uv, dUvDx, dUvDy);
            roughness = clamp(roughness * mr.g, 0.04, 1.0);
            metallic = clamp(metallic * mr.b, 0.0, 1.0);
        }
    }
#endif
    if ((matFlags & GE_CLOD_MAT_FLAG_ALPHA_MASK) != 0u && alpha < alphaCutoff)
        return;

    // Analytical-derivative Specular AA (Tokuyoshi NDF variance filter using barycentric normal derivatives).
    const float normalVariance = kSpecularAAVariance * (dot(dNdx, dNdx) + dot(dNdy, dNdy));
    const float kernelRoughness2 = min(2.0 * normalVariance, kSpecularAAThreshold);
    roughness = GE_SpecularAAFloor(roughness, kernelRoughness2);

    float sunVisibility = 1.0;
    const float depth = uintBitsToFloat(depthBits);
    if (uShadeParams.sunColorAndHasVsm.w > 0.5)
    {
        const uint packedMask = texelFetch(uVirtualShadowMask, pixel, 0).r;
        const float footprint = GE_PrepassReceiverFootprint(vec2(bary.dDepthDx, bary.dDepthDy));
        if (GE_IsPrepassReceiver(packedMask, depth, footprint))
        {
            const uint val = GE_PrepassReceiverValue(packedMask);
            if (val != 255u)
                sunVisibility = float(val) / 254.0;
        }
    }

    const vec3 L = normalize(uShadeParams.sunDirAndIntensity.xyz);
    vec3 V = uView.cameraPosAndNear.xyz - worldPos;
    const float vLen = length(V);
    V = (vLen > 1e-4) ? (V / vLen) : worldN;

    const float alphaR = roughness * roughness;
    const float alpha2 = alphaR * alphaR;
    const vec3 F0 = mix(vec3(0.04), albedo, metallic);

    const float coatDarken = 1.0 - 0.18 * clamp(mat.coatAndTransmission.x, 0.0, 1.0);
    const vec3 sunRadiance = uShadeParams.sunColorAndHasVsm.rgb * (uShadeParams.sunDirAndIntensity.w * sunVisibility);
    const float sunNdotL = max(dot(worldN, L), 0.0);
    vec3 direct = (GE_VisEvalGGX(albedo * coatDarken, metallic, alpha2, F0, worldN, V, L) +
                   GE_VisEvalExtendedLayers(mat, albedo, worldN, V, L, sunNdotL)) * sunRadiance;

    const vec2 screenUv = (vec2(pixel) + 0.5) / max(viewport, vec2(1.0));
    if ((shadeFlags & GE_CLOD_SHADE_FLAG_RESTIR_DIRECT) != 0u)
    {
        direct = max(textureLod(uRestirDirect, screenUv, 0.0).rgb, vec3(0.0));
    }
    else if ((shadeFlags & GE_CLOD_SHADE_FLAG_CLUSTERED_LIGHTS) != 0u && ge_lightHeader.x > 0u)
    {
        const uint tileX = max(ge_clusterParams0.x, 1u);
        const uint tileY = max(ge_clusterParams0.y, 1u);
        const uint depthSlices = max(ge_clusterParams0.z, 1u);
        const uint maxLightsPerCluster = max(ge_clusterParams0.w, 1u);
        const uint clustersX = max(ge_clusterHeader.x, 1u);
        const uint clustersY = max(ge_clusterHeader.y, 1u);
        const float linearDepth = max((ge_viewRel * vec4(worldPos, 1.0)).z, max(ge_viewRanges.x, 1e-4));
        const float zNear = max(ge_viewRanges.x, 1e-4);
        const uint cx = min(uint(pixel.x) / tileX, clustersX - 1u);
        const uint cy = min(uint(pixel.y) / tileY, clustersY - 1u);
        const uint slice = min(uint(max(log(linearDepth / zNear) * ge_viewRanges.z * float(depthSlices), 0.0)),
                               depthSlices - 1u);
        const uint clusterId = cx + cy * clustersX + slice * (clustersX * clustersY);
        const uvec2 clusterData = ge_clusters[clusterId];
        const uint firstIndex = clusterData.x;
        const uint clusterLightCount = min(clusterData.y, maxLightsPerCluster);
        for (uint li = 0u; li < clusterLightCount; ++li)
        {
            const uint lightIdx = ge_lightIndices[firstIndex + li];
            if (lightIdx >= ge_lightHeader.x)
                continue;
            const GE_VisLightPacked lp = ge_lights[lightIdx];
            const uint lightType = lp.meta.x;
            if (lp.meta.w == 0u || lightType == 0u)
                continue;
            const vec3 lightToFrag = worldPos - lp.posRange.xyz;
            const float dist = length(lightToFrag);
            const float range = max(lp.posRange.w, 0.001);
            if (dist > range)
                continue;
            const vec3 lightToFragN = lightToFrag / max(dist, 1e-6);
            float atten = GE_VisLocalLightAttenuation(dist, range, max(lp.areaParams.z, 0.0), lp.areaUp.w);
            if (lightType == 2u)
            {
                const float cosAngle = dot(lightToFragN, lp.dirIntensity.xyz);
                atten *= clamp((cosAngle - lp.spotParams.x) / max(lp.areaParams.w - lp.spotParams.x, 1e-4), 0.0, 1.0);
            }
            if ((shadeFlags & GE_CLOD_SHADE_FLAG_LOCAL_SHADOWS) != 0u && lp.meta.y != 0u)
            {
                if (lightType == 2u)
                    atten *= GE_VisSampleSpotShadow(lightIdx, worldPos, worldN);
                else if (lightType == 1u)
                    atten *= GE_VisSamplePointShadow(lp.shadowSlots.x, lp.posRange.xyz, worldPos, worldN);
            }
            if (atten <= 0.0)
                continue;
            const vec3 lightL = -lightToFragN;
            const float localNdotL = max(dot(worldN, lightL), 0.0);
            const vec3 lightColor = lp.colorAreaWidth.rgb * lp.dirIntensity.w;
            direct += (GE_VisEvalGGX(albedo * coatDarken, metallic, alpha2, F0, worldN, V, lightL) +
                       GE_VisEvalExtendedLayers(mat, albedo, worldN, V, lightL, localNdotL)) * lightColor * atten;
        }
    }

    vec3 indirectIrradiance;
    if ((shadeFlags & GE_CLOD_SHADE_FLAG_WRC_GI) != 0u)
    {
        indirectIrradiance = max(textureLod(uWrcIrradiance, screenUv, 0.0).rgb, vec3(0.0));
    }
    else if ((shadeFlags & GE_CLOD_SHADE_FLAG_DDGI) != 0u)
    {
        indirectIrradiance = max(textureLod(uDdgiIrradiance, screenUv, 0.0).rgb, vec3(0.0));
    }
    else if ((shadeFlags & GE_CLOD_SHADE_FLAG_IBL) != 0u)
    {
        indirectIrradiance = max(textureLod(uIblIrradiance, worldN, 0.0).rgb, vec3(0.0));
    }
    else
    {
        const vec3 skyAmb = uShadeParams.ambientSkyAndGround.rgb;
        const vec3 groundAmb = skyAmb * uShadeParams.ambientSkyAndGround.w;
        indirectIrradiance = mix(groundAmb, skyAmb, worldN.y * 0.5 + 0.5);
    }
    const float NdotV = max(dot(worldN, V), 0.001);
    vec3 kDIndirect = vec3(1.0 - metallic);
    vec3 indirectSpec = vec3(0.0);
    if ((shadeFlags & GE_CLOD_SHADE_FLAG_RESTIR_SPECULAR) != 0u)
    {
        indirectSpec = max(textureLod(uRestirSpecular, screenUv, 0.0).rgb, vec3(0.0)) * ao;
    }
    else if ((shadeFlags & GE_CLOD_SHADE_FLAG_IBL_SPECULAR) != 0u)
    {
        const vec3 R = reflect(-V, worldN);
        const float maxMip = max(float(textureQueryLevels(uIblPrefilter) - 1), 0.0);
        const vec3 prefiltered = max(textureLod(uIblPrefilter, R, roughness * maxMip).rgb, vec3(0.0));
        const vec2 brdf = textureLod(uIblBrdfLut, vec2(NdotV, roughness), 0.0).rg;
        const vec3 fIbl = F0 + (max(vec3(1.0 - roughness), F0) - F0) * pow(1.0 - NdotV, 5.0);
        kDIndirect = (vec3(1.0) - fIbl) * (1.0 - metallic);
        indirectSpec = prefiltered * (fIbl * brdf.x + brdf.y) * ao;
    }
    const float transmissionWeight = clamp(mat.coatAndTransmission.z, 0.0, 1.0);
    const vec3 ambient = albedo * (1.0 - transmissionWeight) * coatDarken * ao * kDIndirect * indirectIrradiance +
        indirectSpec;
    const vec3 shaded = direct + ambient + mat.emissiveAndRoughness.rgb;

    imageStore(oShadedColor, pixel, vec4(shaded, alpha));
    imageStore(oDepth, pixel, vec4(depth, 0.0, 0.0, 0.0));
    imageStore(oNormalRoughness, pixel, vec4(worldN, roughness));
}
