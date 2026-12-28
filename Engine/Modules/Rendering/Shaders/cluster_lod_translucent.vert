#version 450
#extension GL_GOOGLE_include_directive : require

#include "Includes/cluster_lod_vis_common.glsl"

layout(set = 0, binding = 0, std140) uniform CullViewBlock
{
    mat4 viewProj;
    vec4 frustumPlanes[6];
    vec4 cameraPosAndNear;
    vec4 viewportAndError;
    uvec4 candidateAndHzb;
    vec4 extraParams;
} uView;

layout(std430, set = 0, binding = 1) readonly buffer InstancesBlock
{
    ClusterLODInstanceGPU instances[];
} uInstances;

layout(std430, set = 0, binding = 2) readonly buffer ClustersBlock
{
    ClusterLODClusterGPU clusters[];
} uClusters;

layout(std430, set = 0, binding = 3) readonly buffer VerticesBlock
{
    ClusterLODVertexGPU vertices[];
} uVertices;

layout(std430, set = 0, binding = 4) readonly buffer IndicesBlock
{
    uint indices[];
} uIndices;

layout(push_constant) uniform TranslucentPC
{
    uint instanceIndex;
    uint clusterIndex;
    uint materialIndex;
    uint materialCount;
} pc;

layout(location = 0) out vec3 vWorldPos;
layout(location = 1) out vec3 vWorldNormal;
layout(location = 2) out vec2 vUv;
layout(location = 3) flat out uint vMatIdx;

void main()
{
    const ClusterLODInstanceGPU inst = uInstances.instances[pc.instanceIndex];
    const ClusterLODClusterGPU cluster = uClusters.clusters[pc.clusterIndex];
    const uint localIdx = uIndices.indices[cluster.geomRange.z + uint(gl_VertexIndex)];
    const ClusterLODVertexGPU v = uVertices.vertices[cluster.geomRange.x + localIdx];

    const vec4 wPos = inst.modelMatrix * vec4(v.posU.xyz, 1.0);
    const mat3 normalMat = transpose(inverse(mat3(inst.modelMatrix)));
    vWorldPos = wPos.xyz;
    vWorldNormal = normalize(normalMat * v.normalV.xyz);
    vUv = vec2(v.posU.w, v.normalV.w);
    vMatIdx = min(pc.materialIndex, max(pc.materialCount, 1u) - 1u);
    gl_Position = uView.viewProj * wPos;
}
