#define GE_SPECULAR_AA_FLOOR_ONLY
#include "Includes/specular_aa.glsl"
#include "Includes/vis_buffer_derivatives.glsl"
#include "Includes/prepass_receiver_mask.glsl"
#ifdef GE_CLOD_BINDLESS_TEXTURES
#include "Includes/bindless_textures.glsl"
#endif

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

struct ClusterLODVisMaterialGPU
{
    vec4 baseColorAndAlpha;
    vec4 emissiveAndRoughness;
    vec4 metallicAoAndFlags;
    vec4 uvScaleOffset;
    uvec4 textureIndices; // x = albedoTexIdx, y = normalTexIdx, z = metallicRoughnessTexIdx, w = samplerPresetIdx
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

    const uint idxBase = cluster.geomRange.z + triIdx * 3u;
    const uint vBase = cluster.geomRange.x;
    const ClusterLODVertexGPU v0 = uVertices.vertices[vBase + uIndices.indices[idxBase + 0u]];
    const ClusterLODVertexGPU v1 = uVertices.vertices[vBase + uIndices.indices[idxBase + 1u]];
    const ClusterLODVertexGPU v2 = uVertices.vertices[vBase + uIndices.indices[idxBase + 2u]];

    const vec4 wPos0 = inst.modelMatrix * vec4(v0.posU.xyz, 1.0);
    const vec4 wPos1 = inst.modelMatrix * vec4(v1.posU.xyz, 1.0);
    const vec4 wPos2 = inst.modelMatrix * vec4(v2.posU.xyz, 1.0);
    const vec4 c0 = uView.viewProj * wPos0;
    const vec4 c1 = uView.viewProj * wPos1;
    const vec4 c2 = uView.viewProj * wPos2;

    const vec2 viewport = vec2(float(width), float(height));
    const GE_VisBarycentrics bary = GE_VisComputeBarycentricsAndDerivatives(c0, c1, c2, viewport, vec2(pixel) + 0.5);

    const vec3 worldPos = wPos0.xyz * bary.b.x + wPos1.xyz * bary.b.y + wPos2.xyz * bary.b.z;
    const mat3 normalMat = transpose(inverse(mat3(inst.modelMatrix)));
    const vec3 wN0 = normalMat * v0.normalV.xyz;
    const vec3 wN1 = normalMat * v1.normalV.xyz;
    const vec3 wN2 = normalMat * v2.normalV.xyz;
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

    float roughness = clamp(mat.emissiveAndRoughness.w, 0.04, 1.0);
    float metallic = clamp(mat.metallicAoAndFlags.x, 0.0, 1.0);
    const float ao = clamp(mat.metallicAoAndFlags.y, 0.0, 1.0);
    vec3 albedo = max(mat.baseColorAndAlpha.rgb, vec3(0.0));

    const vec2 uv0 = vec2(v0.posU.w, v0.normalV.w);
    const vec2 uv1 = vec2(v1.posU.w, v1.normalV.w);
    const vec2 uv2 = vec2(v2.posU.w, v2.normalV.w);
    const vec2 rawUv = uv0 * bary.b.x + uv1 * bary.b.y + uv2 * bary.b.z;
    const vec2 rawDUvDx = uv0 * bary.dbdx.x + uv1 * bary.dbdx.y + uv2 * bary.dbdx.z;
    const vec2 rawDUvDy = uv0 * bary.dbdy.x + uv1 * bary.dbdy.y + uv2 * bary.dbdy.z;
    const vec2 uv = rawUv * mat.uvScaleOffset.xy + mat.uvScaleOffset.zw;
    const vec2 dUvDx = rawDUvDx * mat.uvScaleOffset.xy;
    const vec2 dUvDy = rawDUvDy * mat.uvScaleOffset.xy;

#ifdef GE_CLOD_BINDLESS_TEXTURES
    if (uShadeParams.viewportAndMaterialCount.w != 0u)
    {
        const uint samplerIdx = mat.textureIndices.w;
        if (mat.textureIndices.x != 0xFFFFFFFFu)
            albedo *= max(textureGrad(GE_BTEX(mat.textureIndices.x, samplerIdx), uv, dUvDx, dUvDy).rgb, vec3(0.0));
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
    const vec3 H = normalize(V + L);

    const float NdotL = max(dot(worldN, L), 0.0);
    const float NdotV = max(dot(worldN, V), 1e-4);
    const float NdotH = max(dot(worldN, H), 0.0);
    const float VdotH = max(dot(V, H), 0.0);

    const float alpha = roughness * roughness;
    const float alpha2 = alpha * alpha;
    const float denom = NdotH * NdotH * (alpha2 - 1.0) + 1.0;
    const float D = alpha2 / max(3.14159265 * denom * denom, 1e-5);
    const float lambdaV = NdotL * sqrt(NdotV * NdotV * (1.0 - alpha2) + alpha2);
    const float lambdaL = NdotV * sqrt(NdotL * NdotL * (1.0 - alpha2) + alpha2);
    const float Vis = 0.5 / max(lambdaV + lambdaL, 1e-4);

    const vec3 F0 = mix(vec3(0.04), albedo, metallic);
    const vec3 F = F0 + (1.0 - F0) * pow(clamp(1.0 - VdotH, 0.0, 1.0), 5.0);
    const vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);

    const vec3 brdf = kD * albedo * 0.318309886 + F * (D * Vis);
    const vec3 direct = brdf * uShadeParams.sunColorAndHasVsm.rgb * (uShadeParams.sunDirAndIntensity.w * NdotL * sunVisibility);
    const vec3 skyAmb = uShadeParams.ambientSkyAndGround.rgb;
    const vec3 groundAmb = skyAmb * uShadeParams.ambientSkyAndGround.w;
    const vec3 ambient = albedo * ao * mix(groundAmb, skyAmb, worldN.y * 0.5 + 0.5);
    const vec3 shaded = direct + ambient + mat.emissiveAndRoughness.rgb;

    imageStore(oShadedColor, pixel, vec4(shaded, mat.baseColorAndAlpha.a));
    imageStore(oDepth, pixel, vec4(depth, 0.0, 0.0, 0.0));
    imageStore(oNormalRoughness, pixel, vec4(worldN, roughness));
}
