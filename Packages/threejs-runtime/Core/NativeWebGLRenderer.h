#pragma once

#include "GlslTranspiler.h"
#include "NativePathTracer.h"

#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Materials/Shader/ShaderMeta.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace GameEngine::Rendering
{
class CommandList;
class IDevice;
} // namespace GameEngine::Rendering

namespace GameEngine::ThreeJsRuntime
{

struct WebGLBuiltinsUbo
{
    float ModelMatrix[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float ModelViewMatrix[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float ProjectionMatrix[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float ViewMatrix[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float NormalMatrix[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float CameraPosition[4] = {0, 0, 0, 1};
    float DepthRemap[4] = {0.5f, 0.5f, 0.0f, 0.0f};
};
static_assert(sizeof(WebGLBuiltinsUbo) == (5 * 16 + 8) * sizeof(float));

enum class WebGLBlendMode : uint8_t
{
    None = 0,
    Normal = 1,
    Additive = 2,
};

enum class WebGLCullSide : uint8_t
{
    Front = 0, // THREE.FrontSide -> cull Back
    Back = 1,  // THREE.BackSide  -> cull Front
    Double = 2 // THREE.DoubleSide -> cull None
};

struct WebGLRecordedDraw
{
    static constexpr uint32_t kInstanceMatrixBytes = 16u * sizeof(float);

    uint32_t ProgramId = 0;
    uint32_t GeometryId = 0;
    uint32_t DrawCount = 0;
    uint32_t FirstVertex = 0;
    uint32_t InstanceCount = 1;
    bool Indexed = false;
    bool IsPoints = false;
    WebGLCullSide Side = WebGLCullSide::Front;
    bool DepthTest = true;
    bool DepthWrite = true;
    WebGLBlendMode Blending = WebGLBlendMode::None;
    WebGLBuiltinsUbo Builtins{};
    // Column-major matrix stream captured at submit time. Geometry can be shared across passes.
    std::vector<uint8_t> InstanceMatrixBytes;
    std::vector<uint8_t> UserUniformBytes;
    std::vector<uint32_t> BoundSamplerTexIds; // Indexed 1:1 with ProgramSamplerBindings(ProgramId)
};

struct WebGLRecordedPass
{
    uint32_t RenderTargetId = 0; // 0 = primary screen output
    bool ClearColor = true;
    bool ClearDepth = true;
    float ClearRgba[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    uint32_t ViewportWidth = 0;
    uint32_t ViewportHeight = 0;
    bool HasScissor = false;
    int32_t Scissor[4] = {0, 0, 0, 0};
    std::vector<WebGLRecordedDraw> Draws;
};

struct WebGLMotionBlurSettings
{
    bool Enabled = false;
    float Intensity = 0.0f;
    float MaxVelocityPixels = 32.0f;
    int32_t SampleCount = 12;
    float VelocityThreshold = 0.5f;
    float DepthWeight = 1.0f;
};

/// Multi-pass GPU executor for Three.js WebGLRenderer / ShaderMaterial / WebGLRenderTarget scenes
/// running on Lucia's IDevice (Vulkan & Metal).
class NativeWebGLRenderer
{
public:
    static constexpr uint32_t kMaxColorTargets = 4;

    NativeWebGLRenderer() = default;
    ~NativeWebGLRenderer();

    NativeWebGLRenderer(const NativeWebGLRenderer&) = delete;
    NativeWebGLRenderer& operator=(const NativeWebGLRenderer&) = delete;

    bool Initialize(Rendering::IDevice* device, const std::filesystem::path& shaderCacheRoot);
    void Shutdown();

    bool IsInitialized() const { return m_Device != nullptr; }
    Rendering::IDevice* Device() const { return m_Device; }

    void SetOutputSize(uint32_t width, uint32_t height);
    uint32_t OutputWidth() const { return m_OutputWidth; }
    uint32_t OutputHeight() const { return m_OutputHeight; }
    Rendering::TextureHandle OutputTexture() const { return m_PrimaryColorTex; }
    Rendering::TextureHandle EnsureAndGetOutputTexture()
    {
        EnsurePrimaryTargets();
        return m_PrimaryColorTex;
    }
    Rendering::ResourceState PrimaryColorState() const { return m_PrimaryColorState; }
    void NotifyPrimaryColorState(Rendering::ResourceState s) { m_PrimaryColorState = s; }
    bool HasUsedWebGL() const { return m_HasUsedWebGL; }
    bool HasRecordedPasses() const { return !m_RecordedPasses.empty(); }
    bool HasPendingExternalPresent() const
    {
        return m_HasPendingExternalPresent || m_HasPendingExternalNativePresent;
    }
    void PresentExternalRgba8(const uint8_t* rgba8, uint32_t width, uint32_t height, bool flipY = false);
    void PresentExternalRgba8(std::vector<uint8_t>&& rgba8, uint32_t width, uint32_t height, bool flipY = false);
    bool PresentExternalNativeTexture(const Rendering::IDevice::ExternalNativeTextureDesc& desc, void* nativeExternalQueue,
                                      uint64_t generation);

    // Hardware ray-traced path tracing controls (BLAS/TLAS + GL_EXT_ray_query)
    void SetPathTracingSettings(const WebGLPathTracingSettings& settings);
    const WebGLPathTracingSettings& PathTracingSettings() const { return m_PathTracingSettings; }
    bool IsPathTracingSupported() const;
    uint32_t PathTracingAccumulatedSamples() const;
    NativePathTracerStats GetPathTracingStats() const;
    void ResetPathTracingAccumulation();
    bool HasPendingPathTraceFrame() const { return m_HasPendingPathTraceFrame; }
    void EnqueuePathTraceFrame(PathTraceFrameDesc frame);

    // Textures
    uint32_t CreateTexture();
    void DestroyTexture(uint32_t texId);
    void ConfigureTexture(uint32_t texId, uint32_t wrapS, uint32_t wrapT, uint32_t minFilter, uint32_t magFilter,
                          bool generateMipmaps, float anisotropy = 1.0f);
    void QueueTextureUpload(uint32_t texId, uint32_t width, uint32_t height, Rendering::TextureFormat format,
                            const void* pixelBytes, size_t byteCount, bool flipY = false);

    // RenderTargets
    uint32_t CreateRenderTarget(uint32_t width, uint32_t height, Rendering::TextureFormat colorFormat, bool hasDepth,
                                uint32_t outColorTexId, uint32_t outDepthTexId, uint32_t samples,
                                bool generateMipmaps);
    uint32_t CreateRenderTarget(uint32_t width, uint32_t height, Rendering::TextureFormat colorFormat, bool hasDepth,
                                const uint32_t* outColorTexIds, uint32_t colorTexCount, uint32_t outDepthTexId,
                                uint32_t samples, bool generateMipmaps);
    void ResizeRenderTarget(uint32_t rtId, uint32_t width, uint32_t height);
    void DestroyRenderTarget(uint32_t rtId);

    // Geometries & shared interleaved vertex buffers
    uint32_t CreateSharedVertexBuffer();
    void DestroySharedVertexBuffer(uint32_t bufId);
    void UploadSharedVertexBufferRange(uint32_t bufId, size_t totalCapacityBytes, size_t byteOffset,
                                       const void* data, size_t byteCount);
    uint32_t CreateGeometry();
    void DestroyGeometry(uint32_t geomId);
    void SetGeometryAttribute(uint32_t geomId, const std::string& name, const float* data, uint32_t itemSize,
                              uint32_t vertexCount, bool instanced);
    void SetGeometryInterleavedAttribute(uint32_t geomId, const std::string& name, uint32_t sharedBufId,
                                         uint32_t itemSize, uint32_t strideBytes, uint32_t offsetBytes,
                                         uint32_t vertexCount, bool instanced);
    void SetGeometryIndex(uint32_t geomId, const void* data, size_t byteCount, bool isUint32, uint32_t indexCount);

    struct UniformMemberLayout
    {
        uint32_t Offset = 0;
        uint32_t Size = 0;
        uint32_t Rows = 1;
        uint32_t Cols = 1;
        uint32_t VecSize = 1;
        std::optional<uint32_t> MatrixStride;
    };

    struct ProgramUniformBinding
    {
        std::string Name;
        UniformMemberLayout Layout;
    };

    struct ProgramSamplerBinding
    {
        std::string Name;
        int32_t DescriptorBinding = -1;
    };

    // Shader Programs (compiled & reflected cleanly via GlslTranspiler + ShaderCompileService)
    uint32_t GetOrCompileProgram(const std::string& vertexSource, const std::string& fragmentSource,
                                 const std::vector<std::pair<std::string, std::string>>& defines, bool isPoints,
                                 bool isDepthMaterial, std::string& outError);
    uint32_t ProgramUserUboSize(uint32_t progId) const;
    const std::vector<ProgramUniformBinding>& ProgramUserUniforms(uint32_t progId) const;
    const std::vector<ProgramSamplerBinding>& ProgramSamplerBindings(uint32_t progId) const;
    static void WriteUniformLayout(uint8_t* dstBytes, size_t dstSize, const UniformMemberLayout& layout,
                                   const float* values, uint32_t valueFloatCount, bool isBool);
    bool BuildUniformBlob(uint32_t progId, std::vector<uint8_t>& outBytes) const;
    bool WriteUniformMember(uint32_t progId, std::vector<uint8_t>& uniformBytes, const std::string& name,
                            const float* values, uint32_t valueFloatCount, bool isBool) const;
    const std::vector<GlslSamplerDesc>& ProgramSamplers(uint32_t progId) const;

    // Post-process controls (host-side Three.js camera motion blur)
    void SetMotionBlurSettings(const WebGLMotionBlurSettings& settings) { m_MotionBlurSettings = settings; }
    const WebGLMotionBlurSettings& MotionBlurSettings() const { return m_MotionBlurSettings; }
    void ResetMotionHistory() { m_HasPrevMainVP = false; }

    // Pass recording & execution
    void EnqueuePass(WebGLRecordedPass pass);
    void RecordFrame(Rendering::CommandList& cmd,
                     std::optional<Rendering::ResourceState> externalEndPrimaryState = std::nullopt);
    bool ExecuteStandalone(std::string& outError);
    bool ReadbackOutputRgba8(std::vector<uint8_t>& outRgba, uint32_t& outWidth, uint32_t& outHeight,
                             std::string& outError);

private:
    struct PendingTextureUpload
    {
        uint32_t TexId = 0;
        uint32_t Width = 1;
        uint32_t Height = 1;
        Rendering::TextureFormat Format = Rendering::TextureFormat::RGBA8_UNORM;
        size_t ByteOffset = 0;
        size_t ByteCount = 0;
        bool FlipY = false;
    };

    struct StagedUploadSlice
    {
        size_t UploadIndex = 0;
        size_t OffsetBytes = 0;
        uint32_t DstPitch = 0;
        uint32_t SrcPitch = 0;
        size_t StagingBytes = 0;
    };

    struct GpuTexture
    {
        uint32_t Id = 0;
        Rendering::TextureHandle Handle{};
        uint32_t Width = 0;
        uint32_t Height = 0;
        uint32_t MipLevels = 1;
        Rendering::TextureFormat Format = Rendering::TextureFormat::RGBA8_UNORM;
        Rendering::ResourceState CurrentState = Rendering::ResourceState::Undefined;
        uint32_t WrapS = 1001; // ClampToEdge default
        uint32_t WrapT = 1001;
        uint32_t MinFilter = 1006; // Linear
        uint32_t MagFilter = 1006;
        float Anisotropy = 1.0f;
        bool GenerateMipmaps = false;
        bool IsDepth = false;
        bool OwnedByRenderTarget = false;
        Rendering::SamplerHandle Sampler{};
    };

    struct GpuRenderTarget
    {
        uint32_t Id = 0;
        uint32_t Width = 1;
        uint32_t Height = 1;
        Rendering::TextureFormat ColorFormat = Rendering::TextureFormat::RGBA8_UNORM;
        bool HasDepth = false;
        uint32_t Samples = 1;
        bool GenerateMipmaps = false;
        uint32_t ColorTargetCount = 0;
        uint32_t ColorTexIds[kMaxColorTargets]{};
        uint32_t DepthTexId = 0;
        Rendering::TextureHandle MsaaColorHandles[kMaxColorTargets]{};
        Rendering::ResourceState MsaaColorStates[kMaxColorTargets] = {
            Rendering::ResourceState::Undefined, Rendering::ResourceState::Undefined,
            Rendering::ResourceState::Undefined, Rendering::ResourceState::Undefined};
        Rendering::TextureHandle InternalDepthHandle{};
        Rendering::ResourceState InternalDepthState = Rendering::ResourceState::Undefined;
    };

    struct SharedVertexBuffer
    {
        Rendering::BufferHandle Buf{};
        size_t CapacityBytes = 0;
        std::vector<uint8_t> CpuBytes;
    };

    struct AttrBuffer
    {
        Rendering::BufferHandle Buf{};
        uint32_t SharedBufId = 0;
        uint32_t ItemSize = 3; // Logical item size in floats (1..4); 1 widens/pads cleanly
        uint32_t UploadFloatsPerItem = 3;
        uint32_t StrideBytes = 0;
        uint32_t OffsetBytes = 0;
        uint32_t VertexCount = 0;
        bool Instanced = false;
        size_t CapacityBytes = 0;
    };

    struct GpuGeometry
    {
        uint32_t Id = 0;
        uint64_t LayoutVersion = 1;
        std::unordered_map<std::string, AttrBuffer> Attributes;
        Rendering::BufferHandle IndexBuf{};
        Rendering::IndexType IndexKind = Rendering::IndexType::Uint16;
        uint32_t IndexCount = 0;
        size_t IndexCapacityBytes = 0;
        PathTraceGeometryData PathTraceData{};
        bool PathTraceDirty = false;
    };

    struct PipelineVariantKey
    {
        uint64_t AttrMaskHash = 0;
        Rendering::TextureFormat ColorFormat = Rendering::TextureFormat::RGBA8_UNORM;
        Rendering::TextureFormat DepthFormat = Rendering::TextureFormat::Unknown;
        uint8_t ColorCount = 1;
        uint8_t Samples = 1;
        WebGLCullSide Side = WebGLCullSide::Front;
        bool DepthTest = true;
        bool DepthWrite = true;
        bool ReversedZ = false;
        WebGLBlendMode Blending = WebGLBlendMode::None;
        bool IsPoints = false;
        bool operator==(const PipelineVariantKey&) const = default;
    };

    struct PipelineVariantKeyHash
    {
        size_t operator()(const PipelineVariantKey& k) const noexcept;
    };

    struct GpuProgram
    {
        struct CachedGeomLayout
        {
            uint64_t LayoutVersion = 0;
            uint64_t AttrHash = 0;
        };

        uint32_t Id = 0;
        TranspiledProgram Transpiled;
        Rendering::ShaderMeta Meta{};
        Rendering::DescriptorSetLayoutDesc Set0Layout{};
        std::vector<Rendering::DescriptorSetLayoutId> DescriptorLayoutIds;
        std::shared_ptr<const std::vector<uint8_t>> VsBytes;
        std::shared_ptr<const std::vector<uint8_t>> FsBytes;
        uint32_t UserUboSize = 0;
        int32_t BuiltinsBinding = -1;
        int32_t UserUboBinding = -1;
        std::unordered_map<std::string, UniformMemberLayout> UserMembers;
        std::vector<ProgramUniformBinding> OrderedUserMembers;
        std::vector<ProgramSamplerBinding> OrderedSamplers;
        std::unordered_map<uint32_t, CachedGeomLayout> GeomLayoutCache;
        std::unordered_map<PipelineVariantKey, Rendering::PipelineHandle, PipelineVariantKeyHash> Pipelines;
    };

    void EnsurePrimaryTargets();
    bool EnsureMotionBlurPipeline();
    void EnsureMotionBlurTextures(uint32_t depthWidth, uint32_t depthHeight, bool needDepthResolve);
    void AllocateRenderTargetResources(GpuRenderTarget& rt);
    void ReleaseRenderTargetResources(GpuRenderTarget& rt);
    Rendering::SamplerHandle ResolveSampler(GpuTexture& tex);
    void FlushTextureUploads(Rendering::CommandList& cmd);
    Rendering::PipelineHandle ResolvePipeline(GpuProgram& prog, const GpuGeometry& geom,
                                              const WebGLRecordedDraw& draw, Rendering::TextureFormat colorFmt,
                                              uint8_t colorCount, Rendering::TextureFormat depthFmt, uint8_t samples,
                                              bool reversedZ);
    void TransitionTexture(Rendering::CommandList& cmd, Rendering::TextureHandle tex, Rendering::ResourceState& state,
                           Rendering::ResourceState targetState, uint32_t baseMip = 0, uint32_t mipCount = 1);

    static constexpr uint32_t kFrameRingCount = 3;

    Rendering::IDevice* m_Device = nullptr;
    std::filesystem::path m_ShaderCacheRoot;

    uint32_t m_NextId = 1;
    uint32_t m_OutputWidth = 1280;
    uint32_t m_OutputHeight = 720;

    Rendering::TextureHandle m_PrimaryColorTex{};
    Rendering::ResourceState m_PrimaryColorState = Rendering::ResourceState::Undefined;
    Rendering::TextureHandle m_PrimaryDepthTex{};
    Rendering::ResourceState m_PrimaryDepthState = Rendering::ResourceState::Undefined;

    WebGLMotionBlurSettings m_MotionBlurSettings{};
    Rendering::TextureHandle m_MotionBlurTempColorTex{};
    Rendering::ResourceState m_MotionBlurTempColorState = Rendering::ResourceState::Undefined;
    Rendering::TextureHandle m_MotionDepthTex{};
    Rendering::ResourceState m_MotionDepthState = Rendering::ResourceState::Undefined;
    uint32_t m_MotionDepthWidth = 0;
    uint32_t m_MotionDepthHeight = 0;
    Rendering::SamplerHandle m_MotionBlurLinearSampler{};
    Rendering::SamplerHandle m_MotionBlurPointSampler{};
    Rendering::PipelineHandle m_MotionBlurPipeline{};
    Rendering::DescriptorSetLayoutDesc m_MotionBlurSet0Layout{};
    int32_t m_MotionBlurUboBinding = -1;
    int32_t m_MotionBlurColorBinding = -1;
    int32_t m_MotionBlurDepthBinding = -1;
    bool m_MotionBlurPipelineAttempted = false;
    float m_PrevMainVP[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    bool m_HasPrevMainVP = false;

    Rendering::TextureHandle m_DefaultWhiteTex{};
    Rendering::ResourceState m_DefaultWhiteState = Rendering::ResourceState::Undefined;
    bool m_DefaultWhiteUploaded = false;
    bool m_HasUsedWebGL = false;
    bool m_HasPendingExternalPresent = false;
    bool m_ExternalPresentFlipY = false;
    uint32_t m_ExternalPresentWidth = 0;
    uint32_t m_ExternalPresentHeight = 0;
    std::vector<uint8_t> m_ExternalPresentBytes;
    Rendering::TextureHandle m_ExternalNativeTex{};
    void* m_ExternalNativePtr = nullptr;
    uint64_t m_ExternalNativeGeneration = 0;
    uint32_t m_ExternalNativeWidth = 0;
    uint32_t m_ExternalNativeHeight = 0;
    void* m_PendingExternalNativeQueue = nullptr;
    bool m_HasPendingExternalNativePresent = false;
    Rendering::SamplerHandle m_DefaultSampler{};
    Rendering::BufferHandle m_DummyAttrBuffer{};

    Rendering::BufferHandle m_UniformRing[kFrameRingCount]{};
    size_t m_UniformRingCapacity[kFrameRingCount]{};
    Rendering::BufferHandle m_TexUploadRing[kFrameRingCount]{};
    size_t m_TexUploadRingCapacity[kFrameRingCount]{};
    Rendering::BufferHandle m_ExternalPresentRing[kFrameRingCount]{};
    size_t m_ExternalPresentRingCapacity[kFrameRingCount]{};
    uint32_t m_ActiveRingSlot = 0;

    // Upload buffers held alive across kFrameRingCount frames so async GPU copies finish safely
    std::vector<Rendering::BufferHandle> m_RetiredStagingBuffers[kFrameRingCount];

    std::unordered_map<uint32_t, GpuTexture> m_Textures;
    std::unordered_map<uint32_t, GpuRenderTarget> m_RenderTargets;
    std::unordered_map<uint32_t, SharedVertexBuffer> m_SharedVertexBuffers;
    std::unordered_map<uint32_t, GpuGeometry> m_Geometries;
    std::unordered_map<std::string, uint32_t> m_ProgramCache;
    std::unordered_map<uint32_t, GpuProgram> m_Programs;
    std::vector<PendingTextureUpload> m_PendingUploads;
    std::vector<uint8_t> m_PendingUploadScratch;
    std::vector<size_t> m_ActiveUploadIndices;
    std::vector<StagedUploadSlice> m_StagedUploadSlices;
    std::vector<WebGLRecordedPass> m_RecordedPasses;

    std::unique_ptr<NativePathTracer> m_PathTracer;
    WebGLPathTracingSettings m_PathTracingSettings{};
    PathTraceFrameDesc m_PendingPathTraceFrame{};
    bool m_HasPendingPathTraceFrame = false;
};

} // namespace GameEngine::ThreeJsRuntime
