#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

#include "Types/FlatMap.h"

#include "AssetCore/GUID.h"
#include "Engine/Rendering/DDGIEmitterMaterials.h"
#include "Engine/Rendering/Pipeline/PipelineFrameResources.h"
#include "Engine/Rendering/RayDenoiserLayout.h"
#include "Engine/Rendering/ResolvedPathTracingSettings.h"
#include "Engine/Rendering/SceneAccelerationStructureService.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialViewInputs.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Core/AccelerationStructure.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Materials/Shader/ShaderMeta.h"

namespace GameEngine
{
struct Mesh;
} // namespace GameEngine

namespace GameEngine::Rendering
{
class GPUScene;
class IDevice;
class ITemporalDenoisedUpscaler;
class ITemporalUpscaler;
class MeshGPURegistry;
struct CameraData;
struct GPUInstance;
} // namespace GameEngine::Rendering

namespace GameEngine::Engine::Renderer
{
class DDGISkinnedGeometry;
class MaterialSystem;
class PathTracingRtPipeline;
class RenderServices;
struct WeatherWindGPU;

struct PathTracingDeformInputs
{
    float DeformationTimeSeconds = 0.0f;
    const WeatherWindGPU* WeatherWind = nullptr;
};

// World-space inputs shared by primary and secondary rays. The texture references belong to
// this graph frame. Flat terrain water leaves the wave counts at zero.
struct PathTracingWaveParams
{
    Mathematics::Vector4 Shape{}; // vertical limit, weight, horizontal limit, choppiness
    std::array<uint32_t, 4> Counts{}; // analytic waves, FFT slices, combined levels, reserved
    std::array<Mathematics::Vector4, 32> Waves{}; // two vectors per Gerstner wave
    std::array<Mathematics::Vector4, 7> Layers{};
};

// Outdoor terrain + water configuration passed into PathTracingService per view.
struct PathTracingOutdoorDesc
{
    bool HasTerrain = false;
    float TerrainCornerX = 0.0f;
    float TerrainCornerZ = 0.0f;
    float TerrainSizeX = 0.0f;
    float TerrainSizeZ = 0.0f;
    float TerrainOriginY = 0.0f;
    float TerrainHeightScale = 1.0f;
    float TerrainMinY = 0.0f;
    float TerrainMaxY = 0.0f;
    uint32_t TerrainHeightBindless = 0u;
    uint32_t TerrainNormalBindless = 0u;
    uint32_t TerrainColorBindless = 0u;
    bool TerrainHeightNormalized = true;

    bool HasWater = false;
    float WaterY = 0.0f;
    float WaterRoughness = 0.03f;
    float WaterIor = 1.333f;
    Mathematics::Vector3 WaterScatter{0.08f, 0.36f, 0.38f};
    float WaterAbsorption = 0.25f;
    float WaterTime = 0.0f;
    float WaterWaveAmplitude = 0.06f;
    float WaterWaveFreq = 0.35f;
    float WaterFoamStrength = 0.15f;
    bool CameraSubmerged = false;
    PathTracingWaveParams Waves{};
    Mathematics::Vector4 OceanExtinction{}; // RGB extinction per meter, w = ocean optics enabled
    Mathematics::Vector4 OceanBody{};       // RGB sky scatter albedo, w = reflection strength
    Mathematics::Vector4 OceanShallow{};    // RGB near-surface tint, w = depth fog start
    Mathematics::Vector4 OceanInscatter{};  // enabled, strength, phase g, depth fog end (0 = automatic)
    Rendering::RenderGraph::RGTexture Displacement{};
    Rendering::RenderGraph::RGTexture Combined{};
    Rendering::SamplerHandle DisplacementSampler{};
    Rendering::SamplerHandle CombinedSampler{};
};

// Native Lucia hardware ray-traced path tracer + edge-avoiding A-Trous denoiser.
// Shares SceneAccelerationStructureService's BLAS pool, DDGISkinnedGeometry posed
// buffers, GPUScene instances, MaterialSystem params & bindless textures, world
// ExtractedLights, emissive triangle MIS, ExposureHistory pre-exposure, and
// ImageBasedLightingFeature irradiance cube with the Forward+ pipeline.
class PathTracingService
{
  public:
    static constexpr uint32_t kMaxDenoisePasses = 5u;
    static constexpr uint32_t kRadianceCacheEntries = 65536u;
    static constexpr size_t kRadianceCacheEntryBytes = 128u; // GE_PTRadCacheEntry (4 vec4/uvec4 + 16 guiding bins)

    PathTracingService(SceneAccelerationStructureService* sceneAS,
                       Rendering::GPUScene* gpuScene,
                       Rendering::MeshGPURegistry* meshRegistry = nullptr);
    ~PathTracingService();
    PathTracingService(const PathTracingService&) = delete;
    PathTracingService& operator=(const PathTracingService&) = delete;

    // Frame-scope AS build schedule (once per app frame when any world enables PathTracingEffect).
    void Schedule(Rendering::RenderGraph::RGFrame& frame,
                  uint64_t sceneEpoch,
                  const MaterialSystem* materials = nullptr,
                  Rendering::BufferHandle skinPaletteBuffer = {},
                  uint64_t skinPaletteBytes = 0,
                  const PathTracingDeformInputs* deformInputs = nullptr);
    void TickInactive();
    void OnDeviceRebuilt();
    void ResetAccumulation();

    bool CanDeclarePass(const PathTracingOutdoorDesc& outdoor = {}) const;
    bool ReplacesOpaqueColor(const Rendering::RenderGraph::RGFrame& frame, uint32_t viewId) const;
    void RequestPipelinesAhead(const ResolvedPathTracingSettings& settings,
                               const PathTracingOutdoorDesc& outdoor = {}, bool hasHeightFog = false);
    void WarmEditorPipelines(const RenderServices& services, uint64_t worldId,
                             const PathTracingOutdoorDesc& outdoor, bool hasHeightFog);
    void SetExtraInstances(std::vector<Rendering::GPUInstance> extraInstances);
    void SetOutdoorOverride(const PathTracingOutdoorDesc* outdoorDesc);
    size_t GetDeformEntryCount() const { return m_DeformEntries.Size(); }
    uint32_t GetUpscalerCacheHitCount() const { return m_UpscalerCacheHitCount; }
    size_t GetReadyDeformEntryCount() const
    {
        size_t ready = 0;
        m_DeformEntries.ForEach([&ready](uint64_t, const DeformEntry& e) {
            if (e.Ready)
                ++ready;
        });
        return ready;
    }

    Rendering::RenderGraph::RGTexture DeclareViewPass(
        RenderServices& services,
        Rendering::RenderGraph::RGFrame& frame,
        uint32_t viewId,
        uint64_t worldId,
        Rendering::RenderGraph::RGTexture sourceHdr,
        Rendering::RenderGraph::RGTexture outputHdr,
        const Pipeline::PipelineBufferBindingRG& exposure,
        const Rendering::CameraData& cam,
        const ResolvedPathTracingSettings& settings,
        Rendering::RenderGraph::RGTexture sceneDepth = {},
        Rendering::RenderGraph::RGTexture motionVectors = {},
        Rendering::RenderGraph::RGTexture normalRoughness = {},
        Rendering::RenderGraph::RGTexture* outReactiveMask = nullptr,
        Pipeline::PipelineBufferBindingRG heightFogParams = {},
        Rendering::RenderGraph::RGTexture skyBackdrop = {},
        const PathTracingOutdoorDesc* outdoorDesc = nullptr,
        Rendering::RenderGraph::RGTexture primaryAlbedo = {},
        Rendering::RenderGraph::RGTexture* outCloudDepth = nullptr);

  private:
    struct RetiredInstanceBuffer
    {
        Rendering::BufferHandle Buffer{};
        uint64_t FrameStamp = 0;
    };

    // Match GE_PTGuide in path_trace_guide.glsl for every storage buffer binding.
    static constexpr size_t kGuideStride = 32u;

    struct ViewBuffers
    {
        uint32_t Width = 0;
        uint32_t Height = 0;
        Rendering::BufferHandle AccumBuf[2]{};
        size_t AccumBytes[2]{};
        Rendering::BufferHandle GuideBuf[2]{};
        size_t GuideBytes[2]{};
        Rendering::BufferHandle MomentsBuf[2]{};
        size_t MomentsBytes[2]{};
        Rendering::BufferHandle DenoisePingBuf{};
        size_t DenoisePingBytes = 0;
        Rendering::BufferHandle DenoisePongBuf{};
        size_t DenoisePongBytes = 0;
        Rendering::BufferHandle ReservoirBuf[2]{};
        size_t ReservoirBytes[2]{};
        Rendering::BufferHandle GiReservoirBuf[2]{};
        size_t GiReservoirBytes[2]{};
        Rendering::BufferHandle WfCountersBuf{};
        size_t WfCountersBytes = 0;
        Rendering::BufferHandle WfStateBuf{};
        size_t WfStateBytes = 0;
        Rendering::BufferHandle WfRayPoolBuf{};
        size_t WfRayPoolBytes = 0;
        Rendering::BufferHandle WfQueuesBuf{};
        size_t WfQueuesBytes = 0;
        uint32_t HistoryIndex = 0;
        Mathematics::Matrix4x4 PrevViewProj{};
        Mathematics::Vector3 PrevCameraPos{};
        bool HasPrevCamera = false;
        bool HistoryInterrupted = false;
        bool PrevCompactColor = false;
        Rendering::RenderGraph::RGFrameStamp OpaqueColorReplacement;
        uint64_t LastSceneHash = 0;
        uint64_t LastCameraHash = 0;
        uint64_t LastInstanceHash = 0;
        uint32_t LastInstanceCount = 0;
        uint32_t PrevTraceWidth = 0;
        uint32_t PrevTraceHeight = 0;
        uint32_t TsrHistoryParity = 0;
        bool HasTsrHistory = false;
        uint32_t TsrOutWidth = 0;
        uint32_t TsrOutHeight = 0;
        std::shared_ptr<Rendering::ITemporalDenoisedUpscaler> MetalFXDenoised;
        std::shared_ptr<Rendering::ITemporalUpscaler> DeviceUpscaler;
        std::shared_ptr<Rendering::ITemporalDenoisedUpscaler> ParkedMetalFXDenoised;
        std::shared_ptr<Rendering::ITemporalUpscaler> ParkedDeviceUpscaler;
        uint32_t UpscalerInW = 0;
        uint32_t UpscalerInH = 0;
        uint32_t UpscalerOutW = 0;
        uint32_t UpscalerOutH = 0;
        uint32_t ParkedUpscalerInW = 0;
        uint32_t ParkedUpscalerInH = 0;
        uint32_t ParkedUpscalerOutW = 0;
        uint32_t ParkedUpscalerOutH = 0;
        bool ParkedUpscalerValid = false;
        bool UpscalerProbed = false;
        uint32_t MotionBlend = 0;
        bool PredictedCameraFrame = false;
        // Captured with the encoder so resized views cannot inherit an old submission.
        std::shared_ptr<std::atomic_bool> UpscalerHasHistory;
        uint32_t AccumulatedSamples = 0;
        uint32_t FrameIndex = 0;
    };

    struct alignas(16) EmissiveTriGPU
    {
        float V0AndArea[4]{};      // xyz = v0WS, w = triangle world area
        float E1AndPad[4]{};       // xyz = v1WS - v0WS, w = editor hidden
        float E2AndPad[4]{};       // xyz = v2WS - v0WS, w = 0
        float EmissiveAndCdf[4]{}; // rgb = scene-linear radiance, w = cumulative CDF
    };
    static_assert(sizeof(EmissiveTriGPU) == 64, "Must match GE_PTEmissiveTri in path_trace.comp");

    struct CachedMeshSource
    {
        GUID AssetGuid{};
        uint32_t SubmeshIndex = 0;
        std::weak_ptr<const Mesh> Geometry{};
    };

    struct DeformEntry
    {
        Rendering::BufferHandle DeformedPositions[2]{};
        uint64_t DeformedPositionsAddress[2]{};
        uint32_t ActiveSlot = 0;
        bool HasPrevPose = false;
        Rendering::AccelerationStructureHandle Blas{};
        uint64_t BlasAddress = 0;
        Rendering::BlasTriangleGeometry Geometry{};
        uint64_t IndexAddress = 0;
        uint32_t VertexCount = 0;
        uint32_t CoreStrideBytes = 0;
        uint32_t FirstIndex = 0;
        uint32_t IndexCount = 0;
        uint32_t IndexKind = 0;
        bool HasUv0 = false;
        bool HasNormal = false;
        bool Ready = false;
        std::shared_ptr<std::atomic<bool>> PendingConfirm;
        uint64_t LastSeenTick = 0;
    };

    void RetireDeformEntry(DeformEntry& entry);

    static Mathematics::Matrix4x4 WorldFromView(const Rendering::CameraData& camera);
    void LoadShaders(bool editorWarmup = false);
    void TickDeferredReclaim();
    void ReleaseViewBuffers();
    void DestroyOwnedBuffer(Rendering::BufferHandle& handle);
    void RebuildEmissiveTriangles(const std::vector<Rendering::GPUInstance>& instances,
                                  const MaterialSystem* materials);
    void RebuildMaterialFlags(const MaterialSystem* materials);
    ViewBuffers* EnsureViewBuffers(uint32_t viewId, uint32_t width, uint32_t height,
                                   uint32_t denoisePasses, bool& outResized);
    bool EnsureWavefrontBuffers(ViewBuffers& vb, uint32_t width, uint32_t height, bool needsExtendedState);
    bool CanUseWavefront(const ResolvedPathTracingSettings& settings) const;
    Rendering::ComputePipelineId MaterialPipeline(Rendering::ComputePipelineId full, bool meshOnly) const;

    SceneAccelerationStructureService* m_SceneAS = nullptr;
    Rendering::GPUScene* m_GpuScene = nullptr;
    Rendering::MeshGPURegistry* m_MeshRegistry = nullptr;
    Rendering::IAccelerationStructureBackend* m_Backend = nullptr;
    Rendering::IDevice* m_Device = nullptr;
    Rendering::TlasSlotHandle m_TlasSlot{};

    std::vector<RetiredInstanceBuffer> m_RetiredInstanceBuffers;
    std::vector<Rendering::TlasInstanceData> m_InstanceScratch;
    FlatMap<uint32_t, ViewBuffers> m_ViewBuffers;
    uint64_t m_FrameClock = 0;
    uint32_t m_LastInstanceCount = 0;
    uint32_t m_UpscalerCacheHitCount = 0;
    uint64_t m_LastSceneEpoch = 0;
    bool m_HaveSceneEpoch = false;
    MaterialRegistryStamp m_LastMaterialStamp{};
    uint64_t m_BuiltInstanceHash = 0;
    uint64_t m_PendingTlasHash = 0;
    bool m_BuiltTlasOpaque = false;
    bool m_PendingTlasOpaque = false;
    bool m_TlasContentValid = false;
    std::shared_ptr<std::atomic<bool>> m_TlasBuildExecuted;
    std::atomic<uint64_t> m_ResetGeneration{0};

    enum class ShaderLoadState : uint8_t { Cold, MissingOnWarmup, Attempted };
    ShaderLoadState m_ShaderLoadState = ShaderLoadState::Cold;
    struct EditorWarmKey
    {
        uint64_t Epoch = ~uint64_t{0};
        bool MeshPrimary = false;
        bool MeshBounce = false;
        bool Direct = false;
        bool Opaque = false;
        bool Extended = false;
        int32_t DenoisePasses = 0;
        bool operator==(const EditorWarmKey&) const = default;
    };
    EditorWarmKey m_WarmedEditorPipelines{};
    std::array<Rendering::ComputePipelineId, 3> m_PendingEditorPipelines{};
    bool m_WarnedBindingMismatch = false;
    Rendering::ComputePipelineId m_TracePipeline{};
    std::unique_ptr<Rendering::ShaderMeta> m_TraceMeta;
    Rendering::DescriptorSetLayoutDesc m_TraceSet0Layout{};
    std::unique_ptr<PathTracingRtPipeline> m_RtPipeline;
    bool m_RtPipelineAttempted = false;
    bool DeclareRayDenoiser(Rendering::RenderGraph::RGFrame& frame, uint32_t viewId, uint32_t width, uint32_t height,
                            Rendering::RenderGraph::RGBuffer signal, Rendering::RenderGraph::RGBuffer guide,
                            Rendering::RenderGraph::RGBuffer output);
    Rendering::ComputePipelineId m_NetworkPipeline{};
    std::unique_ptr<Rendering::ShaderMeta> m_NetworkMeta;
    Rendering::DescriptorSetLayoutDesc m_NetworkSet0Layout{};
    Rendering::BufferHandle m_NetworkWeights{};
    enum class RayDenoiserMode : uint8_t
    {
        ScalarFp32 = 0,
        CoopMatFp16,
        CoopMatInt8K16,
        CoopMatInt8K32,
    };
    RayDenoiserMode m_NetworkMode = RayDenoiserMode::ScalarFp32;
    RayDenoiserRegisterLayout m_NetworkRegLayout = RayDenoiserRegisterLayout::Spill;
    bool m_NetworkLayoutProbeDone = false;
    bool m_NetworkLayoutProbeSubmitted = false;
    uint64_t m_NetworkLayoutProbeFrame = 0;
    Rendering::BufferHandle m_NetworkLayoutProbeReadback{};
    Rendering::ComputePipelineId m_DenoisePipeline{};
    std::array<Rendering::ComputePipelineId, 4> m_MotionDenoisePipelines{};
    std::unique_ptr<Rendering::ShaderMeta> m_DenoiseMeta;
    Rendering::DescriptorSetLayoutDesc m_DenoiseSet0Layout{};
    Rendering::ComputePipelineId m_EnvCdfPipeline{};
    std::unique_ptr<Rendering::ShaderMeta> m_EnvCdfMeta;
    Rendering::DescriptorSetLayoutDesc m_EnvCdfSet0Layout{};
    Rendering::ComputePipelineId m_CacheDecayPipeline{};
    std::unique_ptr<Rendering::ShaderMeta> m_CacheDecayMeta;
    Rendering::DescriptorSetLayoutDesc m_CacheDecaySet0Layout{};
    Rendering::ComputePipelineId m_WfRayGenPipeline{};
    std::unique_ptr<Rendering::ShaderMeta> m_WfRayGenMeta;
    Rendering::DescriptorSetLayoutDesc m_WfRayGenSet0Layout{};
    Rendering::ComputePipelineId m_WfDirectPipeline{};
    std::unique_ptr<Rendering::ShaderMeta> m_WfDirectMeta;
    Rendering::DescriptorSetLayoutDesc m_WfDirectSet0Layout{};
    Rendering::ComputePipelineId m_WfDirectOpaquePipeline{};
    std::unique_ptr<Rendering::ShaderMeta> m_WfDirectOpaqueMeta;
    Rendering::DescriptorSetLayoutDesc m_WfDirectOpaqueSet0Layout{};
    Rendering::ComputePipelineId m_WfOpaquePipeline{};
    std::unique_ptr<Rendering::ShaderMeta> m_WfOpaqueMeta;
    Rendering::DescriptorSetLayoutDesc m_WfOpaqueSet0Layout{};
    Rendering::ComputePipelineId m_WfAnalyticPipeline{};
    std::unique_ptr<Rendering::ShaderMeta> m_WfAnalyticMeta;
    Rendering::DescriptorSetLayoutDesc m_WfAnalyticSet0Layout{};
    Rendering::ComputePipelineId m_WfPrepPipeline{};
    std::unique_ptr<Rendering::ShaderMeta> m_WfPrepMeta;
    Rendering::DescriptorSetLayoutDesc m_WfPrepSet0Layout{};
    Rendering::ComputePipelineId m_WfDiffusePipeline{};
    std::unique_ptr<Rendering::ShaderMeta> m_WfDiffuseMeta;
    Rendering::DescriptorSetLayoutDesc m_WfDiffuseSet0Layout{};
    Rendering::ComputePipelineId m_WfOpaqueDiffusePipeline{};
    std::unique_ptr<Rendering::ShaderMeta> m_WfOpaqueDiffuseMeta;
    Rendering::DescriptorSetLayoutDesc m_WfOpaqueDiffuseSet0Layout{};
    Rendering::ComputePipelineId m_WfGlossyPipeline{};
    std::unique_ptr<Rendering::ShaderMeta> m_WfGlossyMeta;
    Rendering::DescriptorSetLayoutDesc m_WfGlossySet0Layout{};
    Rendering::ComputePipelineId m_WfOpaqueGlossyPipeline{};
    std::unique_ptr<Rendering::ShaderMeta> m_WfOpaqueGlossyMeta;
    Rendering::DescriptorSetLayoutDesc m_WfOpaqueGlossySet0Layout{};
    Rendering::ComputePipelineId m_WfDeltaPipeline{};
    std::unique_ptr<Rendering::ShaderMeta> m_WfDeltaMeta;
    Rendering::DescriptorSetLayoutDesc m_WfDeltaSet0Layout{};
    Rendering::ComputePipelineId m_WfResolvePipeline{};
    Rendering::ComputePipelineId m_MotionResolvePipeline{};
    Rendering::ComputePipelineId m_OpaqueMotionResolvePipeline{};
    Rendering::ComputePipelineId m_CompactDenoisePipeline{};
    std::unique_ptr<Rendering::ShaderMeta> m_WfResolveMeta;
    Rendering::DescriptorSetLayoutDesc m_WfResolveSet0Layout{};
    Rendering::ComputePipelineId m_DeformPipeline{};
    std::unique_ptr<Rendering::ShaderMeta> m_DeformMeta;
    Rendering::DescriptorSetLayoutDesc m_DeformSet0Layout{};
    Rendering::ComputePipelineId m_PredictPipeline{};
    std::unique_ptr<Rendering::ShaderMeta> m_PredictMeta;
    Rendering::DescriptorSetLayoutDesc m_PredictSet0Layout{};
    Rendering::ComputePipelineId m_GuidePackPipeline{};
    std::unique_ptr<Rendering::ShaderMeta> m_GuidePackMeta;
    Rendering::DescriptorSetLayoutDesc m_GuidePackSet0Layout{};
    FlatMap<uint64_t, DeformEntry> m_DeformEntries;
    uint64_t m_DynamicDeformEpoch = 0;
    bool m_WarnedDeformCap = false;
    std::vector<Rendering::GPUInstance> m_ExtraInstances;
    Rendering::BufferHandle m_ActiveInstanceBuffer{};
    size_t m_ActiveInstanceBytes = 0;
    bool m_HasOutdoorOverride = false;
    PathTracingOutdoorDesc m_OutdoorOverride{};
    Rendering::BufferHandle m_EnvCdfBuf{};
    size_t m_EnvCdfBytes = 0;
    Rendering::BufferHandle m_RadianceCacheBuf{};
    size_t m_RadianceCacheBytes = 0;
    uint64_t m_LightingHash = 0;
    uint32_t m_CacheIndex = 0;
    bool m_RadianceCacheInitialized = false;
    uint64_t m_LastEnvCdfBakeCount = ~0ull;
    uint64_t m_LastEnvCdfDigest = 0;
    uint64_t m_LastEnvCdfCubeKey = 0;
    bool m_EnvCdfValid = false;
    Rendering::ComputePipelineId m_RestorePipeline{};
    std::unique_ptr<Rendering::ShaderMeta> m_RestoreMeta;
    Rendering::DescriptorSetLayoutDesc m_RestoreSet0Layout{};
    Rendering::SamplerHandle m_LinearSampler{};
    Rendering::SamplerHandle m_PointSampler{};

    std::unique_ptr<DDGISkinnedGeometry> m_SkinnedGeometry;
    Rendering::BufferHandle m_TickSkinnedRowMapBuffer{};
    uint64_t m_TickSkinnedRowMapOffset = 0;
    uint64_t m_TickSkinnedRowMapBytes = 0;
    Rendering::BufferHandle m_TickSkinnedGeomRowsBuffer{};
    uint64_t m_TickSkinnedGeomRowsOffset = 0;
    uint64_t m_TickSkinnedGeomRowsBytes = 0;
    Rendering::BufferHandle m_TickSkinnedPrevAddrBuffer{};
    uint64_t m_TickSkinnedPrevAddrOffset = 0;
    uint64_t m_TickSkinnedPrevAddrBytes = 0;

    DDGIEmitterMaterials m_EmitterMaterials;
    FlatMap<uint32_t, CachedMeshSource> m_MeshSources;
    const Rendering::MeshGPURegistry* m_CachedRegistry = nullptr;
    uint64_t m_CachedRegistryRevision = 0;
    std::vector<EmissiveTriGPU> m_EmissiveTris;
    bool m_SingleBoxEmitter = false;
    float m_EmissiveTotalWeight = 0.0f;
    uint64_t m_EmissiveHash = 0;
    std::vector<uint32_t> m_MaterialFlags;
    struct StandardPipelines
    {
        Rendering::ComputePipelineId General{};
        Rendering::ComputePipelineId MeshOnly{};
    };
    FlatMap<uint32_t, StandardPipelines> m_StandardPipelines;
    bool m_NeedsExtendedMaterials = false;
    MaterialRegistryStamp m_MaterialFlagsStamp{};
    bool m_ReportedGltfBindlessMissing = false;
    bool m_HasTransmissiveMaterials = false;
    bool m_HasSubsurfaceMaterials = false;
    Mathematics::Vector4 m_TransmissionBounds{};
};

} // namespace GameEngine::Engine::Renderer
