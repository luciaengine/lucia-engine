#pragma once

// Adapted from SamG-Coder/solstice (MIT License, Copyright (c) 2026 SamG-Coder).
// C++ GPU ABI mirrors and compute pipeline helper for GPU-driven ClusterLOD culling
// (dual-ended SW/HW split + HZB two-phase retry + streaming page requests) and the
// subpixel SW compute rasterizer + attribute resolve passes.

#include "Assets/ClusterLOD/MeshClusterLODFoliage.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "Rendering/Core/Handle.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Types/Types.h"

#include <cstdint>
#include <string>

namespace GameEngine::Rendering
{
class CommandList;
class IDevice;
} // namespace GameEngine::Rendering

namespace GameEngine::Engine::Renderer
{

inline constexpr uint32 kClusterLODMaxVertices = 256u;
inline constexpr uint32 kClusterLODMaxTriangles = 128u;
inline constexpr float kClusterLODSoftwareMaxDiameterPx = 40.0f;
// Storage buffers per compute stage required by each ClusterLOD pipeline path:
// SW raster + skinning binds 12 (cluster_lod_skin.comp; raster_sw binds 10),
// VisBuffer tile shading binds 14 (cluster_lod_vis_shade.comp).
inline constexpr uint32 kClusterLODSoftwareRasterMinStorageBuffers = 12u;
inline constexpr uint32 kClusterLODVisPipelineMinStorageBuffers = 14u;
inline constexpr uint32 kClusterLODFlagChildrenMissing = 1u;
inline constexpr uint32 kClusterLODFlagVoxelBrick = 2u;
inline constexpr uint32 kClusterLODNodeFlagLeaf = 0x80000000u;
inline constexpr uint32 kClusterLODNodeFlagInstalled = 0x40000000u;
inline constexpr uint32 kClusterLODNodeClusterCountMask = 0x3FFFFFFFu;
inline constexpr uint32 kClusterLODCandidateFlagPreSelected = 1u;
inline constexpr uint32 kClusterLODMatFlagAlphaMask = 1u;
inline constexpr uint32 kClusterLODMatFlagTwoSided = 2u;
inline constexpr uint32 kClusterLODMatFlagTranslucent = 4u;
inline constexpr uint32 kClusterLODShadeFlagBindless = 1u;
inline constexpr uint32 kClusterLODShadeFlagClusteredLights = 2u;
inline constexpr uint32 kClusterLODShadeFlagIbl = 4u;
inline constexpr uint32 kClusterLODShadeFlagDdgi = 8u;
inline constexpr uint32 kClusterLODShadeFlagIblSpecular = 16u;
inline constexpr uint32 kClusterLODShadeFlagLocalShadows = 32u;
inline constexpr uint32 kClusterLODShadeFlagWrcGi = 64u;
inline constexpr uint32 kClusterLODShadeFlagRestirDirect = 128u;
inline constexpr uint32 kClusterLODShadeFlagRestirSpecular = 256u;
inline constexpr uint32 kClusterLODViewFlagCompressed = 1u;
inline constexpr uint32 kClusterLODInstFlagTwoSided = 1u;
inline constexpr uint32 kClusterLODInstFlagSkinned = 2u;
inline constexpr uint32 kClusterLODInstFlagTranslucent = 4u;
inline constexpr uint32 kClusterLODInstFlagNoShadowCast = 8u;
inline constexpr uint32 kClusterLODDeformFlagSkinned = 1u;
inline constexpr uint32 kClusterLODDeformFlagMorphed = 2u;
inline constexpr uint32 kClusterLODDeformFlag8Bone = 4u;

struct alignas(16) ClusterLODInstanceGPU
{
    float modelMatrix[16] = {
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f,
    };
    // x = uniformScale, y = twoSided (> 0.5), z = rootNodeIndex (as float bits), w = lodErrorScale
    float boundsScaleFlags[4] = {1.0f, 0.0f, 0.0f, 1.0f};
};
static_assert(sizeof(ClusterLODInstanceGPU) == 80, "ClusterLODInstanceGPU must match std430");

struct alignas(16) ClusterLODNodeGPU
{
    float boundSphere[4] = {0.0f, 0.0f, 0.0f, 1.0f}; // xyz center (object space), w radius
    float lodSphere[4] = {0.0f, 0.0f, 0.0f, 0.0f};   // xyz center (object space), w maxChildError
    uint32 childAndPage[4] = {0u, 0u, 0u, 0u};        // firstChild, childCount, clusterStart, clusterCount|flags
    uint32 pageInfo[4] = {0u, 0u, 0u, 0u};            // pageIndex, parentErrorBits, reserved, reserved
};
static_assert(sizeof(ClusterLODNodeGPU) == 64, "ClusterLODNodeGPU must match std430");

struct alignas(16) ClusterLODClusterGPU
{
    float boundSphere[4] = {0.0f, 0.0f, 0.0f, 1.0f};   // xyz center (object space), w radius
    uint32 geomRange[4] = {0u, 0u, 0u, 0u};           // vertexOffset, vertexCount, indexOffset, triangleCount
    float lodErrorAndFlags[4] = {0.0f, 1.0e9f, 0.0f, 0.0f}; // selfError, parentError, pageIndexBits, flagsBits
    uint32 coneAndReserved[4] = {0x7F000000u, 0u, 0u, 0u};  // x = packed LH outward normal cone (0x7F000000 = disabled)
};
static_assert(sizeof(ClusterLODClusterGPU) == 64, "ClusterLODClusterGPU must match std430");

struct alignas(16) ClusterLODVertexGPU
{
    float posU[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float normalV[4] = {0.0f, 1.0f, 0.0f, 0.0f};
};
static_assert(sizeof(ClusterLODVertexGPU) == 32, "ClusterLODVertexGPU must match std430");

struct alignas(16) ClusterLODVisibleClusterGPU
{
    uint32 instanceIndex = 0u;
    uint32 clusterIndex = 0u;
    uint32 flags = 0u;
    uint32 reserved = 0u;
};
static_assert(sizeof(ClusterLODVisibleClusterGPU) == 16, "ClusterLODVisibleClusterGPU must match std430");

struct alignas(16) ClusterLODCullStateGPU
{
    uint32 swCount = 0u;
    uint32 hwCount = 0u;
    uint32 retryCount = 0u;
    uint32 droppedCount = 0u;
    uint32 visibleCapacity = 0u;
    uint32 phase = 0u;
    uint32 totalClaimed = 0u;
    uint32 gpuCandidateCount = 0u;
    uint32 selectedTriangles = 0u;
    uint32 pad0 = 0u;
    uint32 pad1 = 0u;
    uint32 pad2 = 0u;
};
static_assert(sizeof(ClusterLODCullStateGPU) == 48, "ClusterLODCullStateGPU must match std430");

struct ClusterLODCameraCutState
{
    Mathematics::WorldPosition PrevEye{};
    Mathematics::Vector3 PrevForward{0.0f, 0.0f, 1.0f};
    uint32 FramesSinceCut = 6u;
    bool Valid = false;
};

struct ClusterLODCameraCutResult
{
    bool IsCutFrame = false;
    float RenderErrorScale = 1.0f;
    bool DisablePhase1Hzb = false;
};

/// Advances per-view camera-cut state and computes transient LOD error relaxation
/// so cut frames skip stale Phase-1 HZB culling without throttling page requests.
ClusterLODCameraCutResult AdvanceClusterLODCameraCut(ClusterLODCameraCutState& state,
                                                     const Mathematics::WorldPosition& eye,
                                                     const Mathematics::Vector3& forward);

struct alignas(16) ClusterLODDagQueueItemGPU
{
    uint32 instanceIndex = 0u;
    uint32 nodeIndex = 0u;
    uint32 flags = 0u;
    uint32 reserved = 0u;
};
static_assert(sizeof(ClusterLODDagQueueItemGPU) == 16, "ClusterLODDagQueueItemGPU must match std430");

struct alignas(16) ClusterLODDagStateGPU
{
    uint32 inCount = 0u;
    uint32 outCount = 0u;
    uint32 candidateCount = 0u;
    uint32 droppedCount = 0u;
    uint32 maxQueueCapacity = 0u;
    uint32 maxCandidateCapacity = 0u;
    uint32 level = 0u;
    uint32 maxRetryCapacity = 0u;
};
static_assert(sizeof(ClusterLODDagStateGPU) == 32, "ClusterLODDagStateGPU must match std430");

struct alignas(16) ClusterLODIndirectArgsGPU
{
    uint32 dagDispatch[4] = {0u, 1u, 1u, 0u};
    uint32 cullDispatch[4] = {0u, 1u, 1u, 0u};
    uint32 retryDispatch[4] = {0u, 1u, 1u, 0u};
    uint32 swDispatch[4] = {0u, 1u, 1u, 0u};
    uint32 hwCounts[4] = {0u, 0u, 0u, 0u};
    uint32 meshTaskDispatch[4] = {0u, 1u, 1u, 0u};
};
static_assert(sizeof(ClusterLODIndirectArgsGPU) == 96, "ClusterLODIndirectArgsGPU must match std430");

struct ClusterLODDrawIndexedIndirectGPU
{
    uint32 indexCount = 0u;
    uint32 instanceCount = 0u;
    uint32 firstIndex = 0u;
    int32 vertexOffset = 0;
    uint32 firstInstance = 0u;
};
static_assert(sizeof(ClusterLODDrawIndexedIndirectGPU) == 20, "ClusterLODDrawIndexedIndirectGPU must match std430");

struct alignas(16) ClusterLODVertexSkinGPU
{
    uint32 joints0[4] = {0u, 0u, 0u, 0u};
    float weights0[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    uint32 joints1[4] = {0u, 0u, 0u, 0u};
    float weights1[4] = {0.0f, 0.0f, 0.0f, 0.0f};
};
static_assert(sizeof(ClusterLODVertexSkinGPU) == 64, "ClusterLODVertexSkinGPU must match std430");

struct ClusterLODMorphHeaderGPU
{
    uint32 firstDelta = 0u;
    uint32 deltaCount = 0u;
};
static_assert(sizeof(ClusterLODMorphHeaderGPU) == 8, "ClusterLODMorphHeaderGPU must match std430");

struct alignas(16) ClusterLODMorphDeltaGPU
{
    float posDelta[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float normalDeltaAndTarget[4] = {0.0f, 0.0f, 0.0f, 0.0f}; // w = targetIndex (uint bits)
};
static_assert(sizeof(ClusterLODMorphDeltaGPU) == 32, "ClusterLODMorphDeltaGPU must match std430");

struct alignas(16) ClusterLODSkinDispatchGPU
{
    uint32 srcVertexOffset = 0u;
    uint32 dstVertexOffset = 0u;
    uint32 vertexCount = 0u;
    uint32 atlasBoneOffset = 0u;
    uint32 srcClusterOffset = 0u;
    uint32 dstClusterOffset = 0u;
    uint32 clusterCount = 0u;
    uint32 srcNodeOffset = 0u;
    uint32 dstNodeOffset = 0u;
    uint32 nodeCount = 0u;
    uint32 morphWeightOffset = 0u;
    uint32 morphTargetCount = 0u;
    uint32 flags = 0u;
    uint32 pad0 = 0u;
    uint32 pad1 = 0u;
    uint32 pad2 = 0u;
};
static_assert(sizeof(ClusterLODSkinDispatchGPU) == 64, "ClusterLODSkinDispatchGPU must match std430");

struct alignas(16) ClusterLODCullViewGPU
{
    float viewProj[16] = {};
    float frustumPlanes[6][4] = {};
    float cameraPosAndNear[4] = {0.0f, 0.0f, 0.0f, 0.1f};
    float viewportAndError[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    uint32 candidateAndHzb[4] = {0u, 0u, 0u, 1u};
    float extraParams[4] = {kClusterLODSoftwareMaxDiameterPx, 0.0f, 0.0f, 0.0f};
};
static_assert(sizeof(ClusterLODCullViewGPU) == 224, "ClusterLODCullViewGPU must match std140");

struct ClusterLODSoftwareRasterInputs
{
    Rendering::BufferHandle ViewBuffer;
    uint64 ViewSize = sizeof(ClusterLODCullViewGPU);
    Rendering::BufferHandle InstancesBuffer;
    uint64 InstancesSize = 0;
    Rendering::BufferHandle ClustersBuffer;
    uint64 ClustersSize = 0;
    Rendering::BufferHandle CandidatesBuffer;
    uint64 CandidatesSize = 0;
    Rendering::BufferHandle VerticesBuffer;
    uint64 VerticesSize = 0;
    Rendering::BufferHandle IndicesBuffer;
    uint64 IndicesSize = 0;
    Rendering::BufferHandle CompressedDescBuffer;
    uint64 CompressedDescSize = 0;
    Rendering::BufferHandle CompressedWordsBuffer;
    uint64 CompressedWordsSize = 0;
    Rendering::BufferHandle VoxelBricksBuffer;
    uint64 VoxelBricksSize = 0;
    uint32 VoxelBrickCount = 0u;
    Rendering::BufferHandle StateBuffer;
    uint64 StateSize = sizeof(ClusterLODCullStateGPU);
    Rendering::BufferHandle VisibleBuffer;
    uint64 VisibleSize = 0;
    Rendering::BufferHandle RetryBuffer;
    uint64 RetrySize = 0;
    Rendering::BufferHandle PageRequestsBuffer;
    uint64 PageRequestsSize = 0;
    Rendering::BufferHandle VisBuffer; // 2 * width * height * sizeof(uint32)
    uint64 VisBufferSize = 0;
    Rendering::TextureHandle HzbTexture;
    Rendering::SamplerHandle HzbSampler;
    Rendering::TextureHandle OutDepthTexture;
    Rendering::TextureHandle OutNormalUvTexture;
    uint32 CandidateCount = 0u;
    uint32 MaxSwWorkgroups = 0u;
    uint32 Width = 0u;
    uint32 Height = 0u;
};

struct ClusterLODDagTraverseInputs
{
    Rendering::BufferHandle ViewBuffer;
    uint64 ViewSize = sizeof(ClusterLODCullViewGPU);
    Rendering::BufferHandle InstancesBuffer;
    uint64 InstancesSize = 0;
    Rendering::BufferHandle NodesBuffer;
    uint64 NodesSize = 0;
    Rendering::BufferHandle QueueInBuffer;
    uint64 QueueInSize = 0;
    Rendering::TextureHandle HzbTexture;
    Rendering::SamplerHandle HzbSampler;
    Rendering::BufferHandle DagStateBuffer;
    uint64 DagStateSize = sizeof(ClusterLODDagStateGPU);
    Rendering::BufferHandle QueueOutBuffer;
    uint64 QueueOutSize = 0;
    Rendering::BufferHandle CandidatesOutBuffer;
    uint64 CandidatesOutSize = 0;
    Rendering::BufferHandle PageRequestsBuffer;
    uint64 PageRequestsSize = 0;
    Rendering::BufferHandle VisitedNodesBuffer;
    uint64 VisitedNodesSize = 0;
};

struct ClusterLODBuildIndirectInputs
{
    Rendering::BufferHandle DagStateBuffer;
    uint64 DagStateSize = sizeof(ClusterLODDagStateGPU);
    Rendering::BufferHandle CullStateBuffer;
    uint64 CullStateSize = sizeof(ClusterLODCullStateGPU);
    Rendering::BufferHandle ClustersBuffer;
    uint64 ClustersSize = 0;
    Rendering::BufferHandle VisibleBuffer;
    uint64 VisibleSize = 0;
    Rendering::BufferHandle IndirectArgsBuffer;
    uint64 IndirectArgsSize = sizeof(ClusterLODIndirectArgsGPU);
    Rendering::BufferHandle HwDrawsOutBuffer;
    uint64 HwDrawsOutSize = 0;
};

struct ClusterLODSkinInputs
{
    Rendering::BufferHandle RestVerticesBuffer;
    uint64 RestVerticesSize = 0;
    Rendering::BufferHandle VertexSkinsBuffer;
    uint64 VertexSkinsSize = 0;
    Rendering::BufferHandle BonePaletteAtlasBuffer;
    uint64 BonePaletteAtlasSize = 0;
    Rendering::BufferHandle SkinDispatchesBuffer;
    uint64 SkinDispatchesSize = 0;
    Rendering::BufferHandle DeformedVerticesBuffer;
    uint64 DeformedVerticesSize = 0;
    Rendering::BufferHandle ClustersBuffer;
    uint64 ClustersSize = 0;
    Rendering::BufferHandle MorphHeadersBuffer;
    uint64 MorphHeadersSize = 0;
    Rendering::BufferHandle MorphDeltasBuffer;
    uint64 MorphDeltasSize = 0;
    Rendering::BufferHandle MorphWeightsBuffer;
    uint64 MorphWeightsSize = 0;
    Rendering::BufferHandle StaticClustersBuffer;
    uint64 StaticClustersSize = 0;
    Rendering::BufferHandle StaticNodesBuffer;
    uint64 StaticNodesSize = 0;
    Rendering::BufferHandle DeformedNodesBuffer;
    uint64 DeformedNodesSize = 0;
};

class ClusterLODSoftwareRasterizer
{
  public:
    ~ClusterLODSoftwareRasterizer();

    /// Returns false when the device cannot safely run ClusterLOD compute pipelines
    /// (non-SPIR-V shader backend or fewer storage buffers per stage than required).
    static bool IsDeviceSupported(const Rendering::IDevice& device, uint32 minStorageBuffers,
                                  std::string* outReason = nullptr);

    bool Initialize(Rendering::IDevice& device);
    void Shutdown();
    bool IsInitialized() const { return m_Initialized; }
    void RequestPipelinesAhead() const;

    Rendering::ComputePipelineId GetDagTraversePipelineId() const { return m_DagPipeId; }
    Rendering::ComputePipelineId GetBuildIndirectPipelineId() const { return m_BuildIndirectPipeId; }
    Rendering::ComputePipelineId GetCullPipelineId() const { return m_CullPipeId; }
    Rendering::ComputePipelineId GetSkinPipelineId() const { return m_SkinPipeId; }
    Rendering::ComputePipelineId GetRasterPipelineId() const { return m_RasterPipeId; }
    Rendering::ComputePipelineId GetResolvePipelineId() const { return m_ResolvePipeId; }

    static void ExtractReverseZFrustumPlanes(const Mathematics::Matrix4x4& viewProj,
                                             float outPlanes[6][4]);

    void RecordPrepareDeformedSlices(Rendering::CommandList& cmd, const ClusterLODSkinInputs& in,
                                     uint32 dispatchIndex, uint32 elemCount);
    void RecordSkinVertices(Rendering::CommandList& cmd, const ClusterLODSkinInputs& in,
                            uint32 dispatchIndex, uint32 vertexCount);
    void RecordRefitSkinnedClusterBounds(Rendering::CommandList& cmd, const ClusterLODSkinInputs& in,
                                         uint32 dispatchIndex, uint32 clusterCount);
    void RecordDagTraverse(Rendering::CommandList& cmd, const ClusterLODDagTraverseInputs& in,
                           uint32 workgroupCount);
    void RecordDagTraverseIndirect(Rendering::CommandList& cmd, const ClusterLODDagTraverseInputs& in,
                                   Rendering::BufferHandle argsBuffer, uint64 argsOffsetBytes = 0u);
    void RecordBuildIndirect(Rendering::CommandList& cmd, const ClusterLODBuildIndirectInputs& in,
                             uint32 mode, uint32 maxHwDraws);
    void RecordCull(Rendering::CommandList& cmd, const ClusterLODSoftwareRasterInputs& in);
    void RecordCullIndirect(Rendering::CommandList& cmd, const ClusterLODSoftwareRasterInputs& in,
                            Rendering::BufferHandle argsBuffer, uint64 argsOffsetBytes = 0u);
    void RecordSoftwareRasterPass(Rendering::CommandList& cmd,
                                  const ClusterLODSoftwareRasterInputs& in,
                                  uint32 passMode);
    void RecordSoftwareRasterPassIndirect(Rendering::CommandList& cmd,
                                          const ClusterLODSoftwareRasterInputs& in,
                                          uint32 passMode,
                                          Rendering::BufferHandle argsBuffer,
                                          uint64 argsOffsetBytes = 0u);
    void RecordResolve(Rendering::CommandList& cmd, const ClusterLODSoftwareRasterInputs& in);

  private:
    Rendering::IDevice* m_Device = nullptr;
    Rendering::DescriptorSetLayoutDesc m_DagLayout{};
    Rendering::DescriptorSetLayoutDesc m_BuildIndirectLayout{};
    Rendering::DescriptorSetLayoutDesc m_CullLayout{};
    Rendering::DescriptorSetLayoutDesc m_SkinLayout{};
    Rendering::DescriptorSetLayoutDesc m_RasterLayout{};
    Rendering::DescriptorSetLayoutDesc m_ResolveLayout{};
    Rendering::ComputePipelineId m_DagPipeId{};
    Rendering::ComputePipelineId m_BuildIndirectPipeId{};
    Rendering::ComputePipelineId m_CullPipeId{};
    Rendering::ComputePipelineId m_SkinPipeId{};
    Rendering::ComputePipelineId m_RasterPipeId{};
    Rendering::ComputePipelineId m_ResolvePipeId{};
    Rendering::BufferHandle m_FallbackCompressedDesc{};
    Rendering::BufferHandle m_FallbackCompressedWords{};
    bool m_Initialized = false;
};

} // namespace GameEngine::Engine::Renderer
