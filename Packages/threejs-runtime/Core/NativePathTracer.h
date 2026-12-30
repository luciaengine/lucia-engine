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
    bool Denoise = true;
    float DenoiseStrength = 1.0f;
    uint32_t DenoiseIterations = 3;
    float RadianceClamp = 32.0f;
    uint32_t SkyMode = 0u; // 0 = gradient, 1 = solid, 2 = atmosphere
    float SunDir[3] = {0.4f, 0.8f, 0.3f};
    float Aperture = 0.0f;       // Thin-lens radius in world units (0 = pinhole)
    float FocusDistance = 10.0f; // Thin-lens focal plane distance in world units
    uint32_t DiagnosticMode = 0u; // 0 = None, 1 = Coverage, 2 = Normals, 3 = Albedo
};

struct NativePathTracerStats
{
    bool Supported = false;
    uint32_t GeometryCount = 0;
    uint32_t AccumulatedSamples = 0;
    uint32_t DiagnosticMode = 0;
    uint64_t CompactedBlasCount = 0;
    uint64_t InPlaceRefitCount = 0;
    uint64_t IncrementalVertexUploadCount = 0;
};

struct PathTraceGeometryData
{
    std::vector<float> Positions;   // xyz floats (3 * vertexCount)
    std::vector<float> Normals;     // optional nx,ny,nz floats (3 * vertexCount)
    std::vector<float> Uvs;         // optional u,v floats (2 * vertexCount)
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
    uint32_t AlbedoTexId = 0;
    uint32_t NormalTexId = 0;
    uint32_t RoughnessTexId = 0;
    uint32_t MetalnessTexId = 0;
    uint32_t EmissiveTexId = 0;
    float NormalScale = 1.0f;
    float Clearcoat = 0.0f;
    float ClearcoatRoughness = 0.08f;
    float AttenuationColor[3] = {1.0f, 1.0f, 1.0f};
    float AttenuationDistance = 0.0f;
    float UvMatrix[6] = {1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
    float Transmission = 0.0f;
    float Ior = 1.5f;
    float AlphaCutoff = 0.0f;
    bool DoubleSided = false;
};

struct PathTraceLight
{
    uint32_t Type = 0; // 0 = directional, 1 = point, 2 = spot, 3 = rect area
    float PositionOrDir[4] = {0.0f, 1.0f, 0.0f, 0.0f};
    float ColorAndIntensity[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    float DirAndCone[4] = {0.0f, -1.0f, 0.0f, 0.0f}; // spot emission dir + cosOuterCone, or rect normal + width
    float Extra[4] = {0.0f, 1.0f, 0.0f, 0.0f};       // spot w=cosInnerCone; rect xyz=up, w=height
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
    uint32_t EnvMapTexId = 0;
    float EnvMapIntensity = 1.0f;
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
    NativePathTracerStats GetStats() const;
    void ResetAccumulation();

    void UpsertGeometry(uint32_t geomId, const PathTraceGeometryData& data);
    void RemoveGeometry(uint32_t geomId);
    void UpsertTexture(uint32_t texId, uint32_t width, uint32_t height, const uint8_t* rgba8, bool flipY = false);
    void RemoveTexture(uint32_t texId);

    bool RecordFrame(Rendering::CommandList& cmd, const WebGLPathTracingSettings& settings,
                     const PathTraceFrameDesc& frame, Rendering::TextureHandle dstTex,
                     Rendering::ResourceState& dstState, uint32_t dstW, uint32_t dstH);

private:
    static constexpr uint32_t kRingCount = 3;
    static constexpr uint32_t kMaxDenoisePasses = 5;
    static constexpr uint32_t kMaxPtTextureDim = 2048;
    static constexpr uint32_t kMinCompactionTriangles = 1024;

    struct PtTextureEntry
    {
        uint32_t Width = 0;
        uint32_t Height = 0;
        bool FlipY = false;
        std::vector<uint32_t> PackedRgba;
    };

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
        bool IsDynamic = false;
        bool NeedsBuild = false;
        bool NeedsUpdate = false;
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
        Rendering::BufferHandle DenoiseParamsUbo[kMaxDenoisePasses]{};
        Rendering::DescriptorSetHandle DenoiseDescSet[kMaxDenoisePasses]{};
    };

    bool EnsureInitialized();
    void RebuildGlobalMeshBuffersIfDirty();
    void RebuildGlobalTextureBuffersIfDirty();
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
    Rendering::DescriptorSetLayoutDesc m_DenoiseSet0Layout{};
    Rendering::PipelineHandle m_DenoisePipeline{};
    Rendering::TlasSlotHandle m_TlasSlot{};

    std::unordered_map<uint32_t, BlasGeometryEntry> m_Geometries;
    std::unordered_map<uint32_t, std::pair<uint32_t, uint32_t>> m_GeomOffsets; // geomId -> (vertexOffset, indexOffset)
    bool m_MeshBuffersDirty = true;

    std::unordered_map<uint32_t, PtTextureEntry> m_Textures;
    std::unordered_map<uint32_t, uint32_t> m_TexIdToSlot;
    bool m_TexBuffersDirty = true;
    uint64_t m_TextureRevision = 0;

    Rendering::BufferHandle m_GlobalVerticesBuf{};
    size_t m_GlobalVerticesCap = 0;
    Rendering::BufferHandle m_GlobalIndicesBuf{};
    size_t m_GlobalIndicesCap = 0;
    Rendering::BufferHandle m_GlobalTexelsBuf{};
    size_t m_GlobalTexelsCap = 0;
    Rendering::BufferHandle m_GlobalTexDescsBuf{};
    size_t m_GlobalTexDescsCap = 0;

    Rendering::BufferHandle m_AccumBuf[2]{};
    size_t m_AccumCap[2]{};
    Rendering::BufferHandle m_GuideBuf[2]{};
    size_t m_GuideCap[2]{};
    Rendering::BufferHandle m_MomentsBuf[2]{};
    size_t m_MomentsCap[2]{};
    Rendering::BufferHandle m_DenoisePingBuf{};
    size_t m_DenoisePingCap = 0;
    Rendering::BufferHandle m_DenoisePongBuf{};
    size_t m_DenoisePongCap = 0;
    Rendering::BufferHandle m_OutputRgbaBuf{};
    size_t m_OutputRgbaCap = 0;

    RingSlot m_Rings[kRingCount]{};
    uint32_t m_RingCursor = 0;

    uint32_t m_HistoryIndex = 0;
    float m_PrevViewProj[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float m_PrevCameraPos[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    bool m_HasPrevCamera = false;
    uint64_t m_LastSceneHash = 0;
    uint64_t m_LastCameraHash = 0;
    uint32_t m_AccumulatedSamples = 0;
    uint32_t m_FrameIndex = 0;
    uint32_t m_LastDiagnosticMode = 0;
    uint64_t m_InPlaceRefitCount = 0;
    uint64_t m_IncrementalVertexUploadCount = 0;
};

} // namespace GameEngine::ThreeJsRuntime
