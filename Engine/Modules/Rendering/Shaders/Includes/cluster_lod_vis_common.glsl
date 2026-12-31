#ifndef GE_CLUSTER_LOD_VIS_COMMON_GLSL
#define GE_CLUSTER_LOD_VIS_COMMON_GLSL

// Adapted from SamG-Coder/solstice (MIT License, Copyright (c) 2026 SamG-Coder).
// Shared GPU ABI, hierarchical LOD culling / page request constants, and packed
// 32-bit visibility ID helpers for ClusterLOD SW compute rasterization and resolve.

const uint GE_CLOD_MAX_CLUSTER_VERTICES = 256u;
const uint GE_CLOD_MAX_CLUSTER_TRIANGLES = 128u;
const float GE_CLOD_SUBPIXEL = 256.0;
const int GE_CLOD_SUBPIXEL_I = 256;
// Coordinates are shifted to the triangle's integer bounding-box origin before scaling by 256,
// so any extent <= 120 px keeps all signed 32-bit edge products strictly below INT32_MAX.
const float GE_CLOD_MAX_EXTENT_PX = 120.0;

const float GE_CLOD_SOFTWARE_MAX_DIAMETER_PX = 40.0;
const uint GE_CLOD_REQUEST_KEEP = 1u;
const uint GE_CLOD_REQUEST_LOWEST_LOAD = 2u;
const float GE_CLOD_REQUEST_PER_PIXEL = 16.0;
const uint GE_CLOD_CLUSTER_FLAG_CHILDREN_MISSING = 1u;
const uint GE_CLOD_CLUSTER_FLAG_VOXEL_BRICK = 2u;
const uint GE_CLOD_VOXEL_FLAG_VALID = 0x01000000u;
const uint GE_CLOD_NODE_FLAG_LEAF = 0x80000000u;
const uint GE_CLOD_NODE_FLAG_INSTALLED = 0x40000000u;
const uint GE_CLOD_NODE_CLUSTER_COUNT_MASK = 0x3FFFFFFFu;
const uint GE_CLOD_CANDIDATE_FLAG_PRE_SELECTED = 1u;
const uint GE_CLOD_MAT_FLAG_ALPHA_MASK = 1u;
const uint GE_CLOD_MAT_FLAG_TWO_SIDED = 2u;
const uint GE_CLOD_MAT_FLAG_TRANSLUCENT = 4u;
const uint GE_CLOD_SHADE_FLAG_BINDLESS = 1u;
const uint GE_CLOD_SHADE_FLAG_CLUSTERED_LIGHTS = 2u;
const uint GE_CLOD_SHADE_FLAG_IBL = 4u;
const uint GE_CLOD_SHADE_FLAG_DDGI = 8u;
const uint GE_CLOD_SHADE_FLAG_IBL_SPECULAR = 16u;
const uint GE_CLOD_SHADE_FLAG_LOCAL_SHADOWS = 32u;
const uint GE_CLOD_SHADE_FLAG_WRC_GI = 64u;
const uint GE_CLOD_SHADE_FLAG_RESTIR_DIRECT = 128u;
const uint GE_CLOD_SHADE_FLAG_RESTIR_SPECULAR = 256u;
const uint GE_CLOD_VIEW_FLAG_COMPRESSED = 1u;
const uint GE_CLOD_INST_FLAG_TWO_SIDED = 1u;
const uint GE_CLOD_INST_FLAG_SKINNED = 2u;
const uint GE_CLOD_INST_FLAG_TRANSLUCENT = 4u;
const uint GE_CLOD_INST_FLAG_NO_SHADOW_CAST = 8u;
const uint GE_CLOD_DEFORM_FLAG_SKINNED = 1u;
const uint GE_CLOD_DEFORM_FLAG_MORPHED = 2u;
const uint GE_CLOD_DEFORM_FLAG_8BONE = 4u;

struct ClusterLODInstanceGPU
{
    mat4 modelMatrix;      // 64B
    vec4 boundsScaleFlags; // 16B: x=uniformScale, y=twoSided(>0.5), z=rootNodeIndex(uint bits), w=lodErrorScale
};

struct ClusterLODNodeGPU
{
    vec4 boundSphere;  // xyz center, w radius
    vec4 lodSphere;    // xyz center, w maxChildError
    uvec4 childAndPage; // x=firstChild, y=childCount, z=clusterStart, w=clusterCount|leaf/installed bits
    uvec4 pageInfo;    // x=pageIndex, y=parentErrorBits, z=reserved, w=reserved
};

struct ClusterLODClusterGPU
{
    vec4 boundSphere;      // xyz center (object space), w radius
    uvec4 geomRange;       // x=vertexOffset, y=vertexCount, z=indexOffset, w=triangleCount
    vec4 lodErrorAndFlags; // x=selfError, y=parentError, z=pageIndex(uint bits), w=flags(uint bits)
    uvec4 coneAndReserved; // x=packed LH outward normal cone (0x7F000000 = disabled)
};

struct ClusterLODVertexGPU
{
    vec4 posU;    // xyz position, w u
    vec4 normalV; // xyz normal, w v
};

struct ClusterLODVoxelBrickGPU
{
    vec4 aabbMinAndVoxelSizeX; // xyz = brick min (object space), w = voxelSize.x
    uint occupancyLo;          // bits 0..31  (x + y*4 + z*16)
    uint occupancyHi;          // bits 32..63
    uint voxelSizeYZPacked;    // half2(voxelSize.y, voxelSize.z)
    uint flagsAndAlpha;        // bits 0..7 = coverage, bits 8..23 = materialIndex, bit 24 = valid
};

struct ClusterLODVisibleClusterGPU
{
    uint instanceIndex;
    uint clusterIndex;
    uint flags;
    uint reserved;
};

struct ClusterLODCullStateGPU
{
    uint swCount;
    uint hwCount;
    uint retryCount;
    uint droppedCount;
    uint visibleCapacity;
    uint phase;
    uint totalClaimed;
    uint gpuCandidateCount;
    uint selectedTriangles;
    uint pad0;
    uint pad1;
    uint pad2;
};

struct ClusterLODDagQueueItemGPU
{
    uint instanceIndex;
    uint nodeIndex;
    uint flags;
    uint reserved;
};

struct ClusterLODDagStateGPU
{
    uint inCount;
    uint outCount;
    uint candidateCount;
    uint droppedCount;
    uint maxQueueCapacity;
    uint maxCandidateCapacity;
    uint level;
    uint maxRetryCapacity;
};

struct ClusterLODIndirectArgsGPU
{
    uvec4 dagDispatch;
    uvec4 cullDispatch;
    uvec4 retryDispatch;
    uvec4 swDispatch;
    uvec4 hwCounts;
    uvec4 meshTaskDispatch;
};

struct ClusterLODDrawIndexedIndirectGPU
{
    uint indexCount;
    uint instanceCount;
    uint firstIndex;
    int vertexOffset;
    uint firstInstance;
};

struct ClusterLODVertexSkinGPU
{
    uvec4 joints0;
    vec4 weights0;
    uvec4 joints1;
    vec4 weights1;
};

struct ClusterLODMorphHeaderGPU
{
    uint firstDelta;
    uint deltaCount;
};

struct ClusterLODMorphDeltaGPU
{
    vec4 posDelta;
    vec4 normalDeltaAndTarget; // w = targetIndex (uint bits)
};

struct ClusterLODSkinDispatchGPU
{
    uint srcVertexOffset;
    uint dstVertexOffset;
    uint vertexCount;
    uint atlasBoneOffset;
    uint srcClusterOffset;
    uint dstClusterOffset;
    uint clusterCount;
    uint srcNodeOffset;
    uint dstNodeOffset;
    uint nodeCount;
    uint morphWeightOffset;
    uint morphTargetCount;
    uint flags;
    uint pad0;
    uint pad1;
    uint pad2;
};

bool GE_InstTwoSided(float flags)
{
    return (uint(max(flags, 0.0) + 0.5) & GE_CLOD_INST_FLAG_TWO_SIDED) != 0u;
}

bool GE_InstSkinned(float flags)
{
    return (uint(max(flags, 0.0) + 0.5) & GE_CLOD_INST_FLAG_SKINNED) != 0u;
}

bool GE_InstTranslucent(float flags)
{
    return (uint(max(flags, 0.0) + 0.5) & GE_CLOD_INST_FLAG_TRANSLUCENT) != 0u;
}

// Zero = sky/empty; non-zero encodes visibleClusterIdx + 1 in high bits and triangle index (0..127) in low 7 bits.
uint GE_PackVisId(uint visibleClusterIdx, uint triIdx)
{
    return ((visibleClusterIdx + 1u) << 7u) | (triIdx & 0x7Fu);
}

uint GE_UnpackVisCluster(uint visId)
{
    return (visId >> 7u) - 1u;
}

uint GE_UnpackVisTri(uint visId)
{
    return visId & 0x7Fu;
}

vec2 GE_ClusterNdcToPixel(vec2 ndc, vec2 viewportSize)
{
    return vec2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5) * viewportSize;
}

#endif
