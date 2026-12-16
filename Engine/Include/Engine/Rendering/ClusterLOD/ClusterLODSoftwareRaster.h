#pragma once

// Adapted from SamG-Coder/solstice (MIT License, Copyright (c) 2026 SamG-Coder).
// C++ GPU ABI mirrors and compute pipeline helper for GPU-driven ClusterLOD culling
// (dual-ended SW/HW split + HZB two-phase retry + streaming page requests) and the
// subpixel SW compute rasterizer + attribute resolve passes.

#include "Mathematics/Matrix4x4.h"
#include "Rendering/Core/Handle.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Types/Types.h"

#include <cstdint>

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
inline constexpr uint32 kClusterLODFlagChildrenMissing = 1u;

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

struct alignas(16) ClusterLODClusterGPU
{
    float boundSphere[4] = {0.0f, 0.0f, 0.0f, 1.0f};   // xyz center (object space), w radius
    uint32 geomRange[4] = {0u, 0u, 0u, 0u};           // vertexOffset, vertexCount, indexOffset, triangleCount
    float lodErrorAndFlags[4] = {0.0f, 1.0e9f, 0.0f, 0.0f}; // selfError, parentError, pageIndexBits, flagsBits
};
static_assert(sizeof(ClusterLODClusterGPU) == 48, "ClusterLODClusterGPU must match std430");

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
    uint32 pad1 = 0u;
};
static_assert(sizeof(ClusterLODCullStateGPU) == 32, "ClusterLODCullStateGPU must match std430");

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

class ClusterLODSoftwareRasterizer
{
  public:
    ~ClusterLODSoftwareRasterizer();

    bool Initialize(Rendering::IDevice& device);
    void Shutdown();
    bool IsInitialized() const { return m_Initialized; }
    void RequestPipelinesAhead() const;

    static void ExtractReverseZFrustumPlanes(const Mathematics::Matrix4x4& viewProj,
                                             float outPlanes[6][4]);

    void RecordCull(Rendering::CommandList& cmd, const ClusterLODSoftwareRasterInputs& in);
    void RecordSoftwareRasterPass(Rendering::CommandList& cmd,
                                  const ClusterLODSoftwareRasterInputs& in,
                                  uint32 passMode);
    void RecordResolve(Rendering::CommandList& cmd, const ClusterLODSoftwareRasterInputs& in);

  private:
    Rendering::IDevice* m_Device = nullptr;
    Rendering::DescriptorSetLayoutDesc m_CullLayout{};
    Rendering::DescriptorSetLayoutDesc m_RasterLayout{};
    Rendering::DescriptorSetLayoutDesc m_ResolveLayout{};
    Rendering::ComputePipelineId m_CullPipeId{};
    Rendering::ComputePipelineId m_RasterPipeId{};
    Rendering::ComputePipelineId m_ResolvePipeId{};
    bool m_Initialized = false;
};

} // namespace GameEngine::Engine::Renderer
