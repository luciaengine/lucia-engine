#pragma once

#include "Rendering/Core/AccelerationStructure.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"

#include <cstdint>
#include <filesystem>
#include <unordered_map>
#include <vector>

namespace GameEngine::ThreeJsRuntime
{

struct WebGLPathTracingSettings
{
    bool Enabled = false;
    uint32_t MaxBounces = 4;
    uint32_t SamplesPerPixel = 1;
    bool Accumulate = true;
    float Exposure = 1.0f;
    float SkyIntensity = 1.0f;
};

struct PathTraceGeometryData
{
    std::vector<float> Positions;   // xyz floats (3 * vertexCount)
    std::vector<float> Normals;     // optional nx,ny,nz floats (3 * vertexCount)
    std::vector<uint32_t> Indices;  // uint32 triangle indices (optional; auto-generated if empty)
    uint64_t Version = 0;
};

struct PathTraceInstance
{
    uint32_t GeometryId = 0;
    float ModelMatrix[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float NormalMatrix[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float Albedo[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    float Emissive[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    float Roughness = 0.5f;
    float Metalness = 0.0f;
};

struct PathTraceLight
{
    uint32_t Type = 0; // 0 = directional, 1 = point
    float PositionOrDir[4] = {0.0f, 1.0f, 0.0f, 0.0f};
    float ColorAndIntensity[4] = {1.0f, 1.0f, 1.0f, 1.0f};
};

struct PathTraceFrameDesc
{
    uint32_t Width = 1;
    uint32_t Height = 1;
    float ViewMatrix[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float ProjectionMatrix[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float CameraPosition[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    float BackgroundRgb[3] = {0.0f, 0.0f, 0.0f};
    bool HasBackground = false;
    float AmbientRgb[3] = {0.06f, 0.07f, 0.09f};
    std::vector<PathTraceInstance> Instances;
    std::vector<PathTraceLight> Lights;
};

/// Hardware ray-traced path tracer (BLAS/TLAS + GL_EXT_ray_query) running directly on Lucia's IDevice.
class NativePathTracer
{
public:
    NativePathTracer() = default;
    ~NativePathTracer();

    NativePathTracer(const NativePathTracer&) = delete;
    NativePathTracer& operator=(const NativePathTracer&) = delete;

    bool Initialize(Rendering::IDevice* device, const std::filesystem::path& shaderCacheRoot);
    void Shutdown();

    bool IsSupported() const;
    uint32_t AccumulatedSamples() const { return m_AccumulatedSamples; }
    void ResetAccumulation();

    void UpsertGeometry(uint32_t geomId, const PathTraceGeometryData& data);
    void RemoveGeometry(uint32_t geomId);

    bool RecordFrame(Rendering::CommandList& cmd, const WebGLPathTracingSettings& settings,
                     const PathTraceFrameDesc& frame, Rendering::TextureHandle dstTex,
                     Rendering::ResourceState& dstState, uint32_t dstW, uint32_t dstH);

private:
    static constexpr uint32_t kRingCount = 3;

    struct BlasGeometryEntry
    {
        uint32_t GeometryId = 0;
        uint64_t Version = 0;
        std::vector<float> PackedVertices; // pos3 + norm3 -> stored as 8 floats (pos4, norm4) per vertex
        std::vector<uint32_t> Indices;
        uint32_t VertexCount = 0;
        uint32_t TriangleCount = 0;
        Rendering::BufferHandle BlasVertexBuf{};
        Rendering::BufferHandle BlasIndexBuf{};
        Rendering::AccelerationStructureHandle Blas{};
        bool NeedsBuild = false;
        Rendering::BlasTriangleGeometry BlasDesc{};
    };

    struct RingSlot
    {
        Rendering::BufferHandle ParamsUbo{};
        Rendering::BufferHandle InstanceTlasBuf{};
        size_t InstanceTlasCap = 0;
        Rendering::BufferHandle PtInstancesBuf{};
        size_t PtInstancesCap = 0;
        Rendering::BufferHandle PtLightsBuf{};
        size_t PtLightsCap = 0;
        Rendering::DescriptorSetHandle DescSet{};
    };

    bool EnsureInitialized();
    void RebuildGlobalMeshBuffersIfDirty();
    void EnsureAccumAndOutputBuffers(uint32_t width, uint32_t height, uint32_t rowStridePixels);
    bool EnsureUploadBuffer(Rendering::BufferHandle& buf, size_t& cap, size_t neededBytes, uint32_t usage,
                            const char* debugName);

    Rendering::IDevice* m_Device = nullptr;
    Rendering::IAccelerationStructureBackend* m_AsBackend = nullptr;
    std::filesystem::path m_ShaderCacheRoot;

    bool m_PipelineInitAttempted = false;
    bool m_PipelineReady = false;

    Rendering::DescriptorSetLayoutDesc m_Set0Layout{};
    Rendering::PipelineHandle m_Pipeline{};
    Rendering::TlasSlotHandle m_TlasSlot{};

    std::unordered_map<uint32_t, BlasGeometryEntry> m_Geometries;
    std::unordered_map<uint32_t, std::pair<uint32_t, uint32_t>> m_GeomOffsets; // geomId -> (vertexOffset, indexOffset)
    bool m_MeshBuffersDirty = true;

    Rendering::BufferHandle m_GlobalVerticesBuf{};
    size_t m_GlobalVerticesCap = 0;
    Rendering::BufferHandle m_GlobalIndicesBuf{};
    size_t m_GlobalIndicesCap = 0;

    Rendering::BufferHandle m_AccumBuf{};
    size_t m_AccumCap = 0;
    Rendering::BufferHandle m_OutputRgbaBuf{};
    size_t m_OutputRgbaCap = 0;

    RingSlot m_Rings[kRingCount]{};
    uint32_t m_RingCursor = 0;

    uint64_t m_LastFrameHash = 0;
    uint32_t m_AccumulatedSamples = 0;
    uint32_t m_FrameIndex = 0;
};

} // namespace GameEngine::ThreeJsRuntime
