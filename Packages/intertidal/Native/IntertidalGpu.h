// Ported from jeantimex/Intertidal web/src/core/gpu.ts (MIT License).
// Copyright (c) 2026 Yong Su (jeantimex). See Packages/intertidal/Licenses/Intertidal-MIT.txt.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#if defined(GE_INTERTIDAL_HAS_WGPU)
#include <webgpu/webgpu.h>
#include <webgpu/wgpu.h>
#endif

namespace GameEngine::Intertidal
{

// Resolves the directory containing Intertidal's verbatim WGSL shaders.
std::filesystem::path ResolveDefaultShadersDirectory();

// Loads all *.wgsl files under a directory into a unique-stem map.
class ShaderLibrary
{
public:
    bool LoadFromDirectory(const std::filesystem::path& directory, std::string* outError = nullptr);
    bool Empty() const noexcept { return m_Files.empty(); }
    std::size_t Size() const noexcept { return m_Files.size(); }

    bool Contains(std::string_view name) const;
    const std::string* Find(std::string_view name) const;
    bool Join(const std::vector<std::string_view>& names, std::string& outCode,
              std::string* outError = nullptr) const;

private:
    std::unordered_map<std::string, std::string> m_Files;
};

enum class WgslBindingKind : std::uint8_t
{
    UniformBuffer,
    StorageBufferReadOnly,
    StorageBufferReadWrite,
    Sampler,
    SampledTexture2D,
    SampledTexture3D,
    UnfilterableTexture2D,
    StorageTexture3DRgba16FloatWrite
};

struct WgslBindingSlot
{
    std::uint32_t Group = 0u;
    std::uint32_t Binding = 0u;
    std::string Name;
    WgslBindingKind Kind = WgslBindingKind::UniformBuffer;
};

// Strips WGSL comments (// and nested /* */).
std::string StripWgslComments(std::string_view code);

// Parses all @group(G) @binding(B) var... declarations from WGSL source.
std::vector<WgslBindingSlot> ParseWgslBindings(std::string_view code);

// Parses @workgroup_size(x[,y[,z]]) immediately before `fn <entryPoint>`.
bool ParseWgslWorkgroupSize(std::string_view code, std::string_view entryPoint,
                            std::array<std::uint32_t, 3>& outSize);

// Folds a flat particle count into rows of 65536 (matching linear() in gpu.ts).
inline std::array<std::uint32_t, 3> LinearDispatchItems(std::uint32_t count) noexcept
{
    constexpr std::uint32_t kRow = 65536u;
    if (count == 0u)
        return {0u, 1u, 1u};
    return {count < kRow ? count : kRow, (count + kRow - 1u) / kRow, 1u};
}

using ShaderConstantList = std::vector<std::pair<std::string, double>>;

enum class RenderBlendMode : std::uint8_t
{
    None,
    Add,
    Over,
    PremultipliedLayer,
    AddKeepHighest
};

#if defined(GE_INTERTIDAL_HAS_WGPU)

struct GpuBuffer
{
    WGPUBuffer Handle = nullptr;
    std::uint64_t SizeBytes = 0u;
    std::uint64_t Id = 0u;
    std::string Label;
};

struct GpuTexture
{
    WGPUTexture Handle = nullptr;
    WGPUTextureView DefaultView = nullptr;
    std::uint64_t ViewId = 0u;
    std::uint32_t Width = 0u;
    std::uint32_t Height = 0u;
    std::uint32_t Depth = 1u;
    WGPUTextureFormat Format = WGPUTextureFormat_Undefined;
    std::string Label;
};

struct GpuSampler
{
    WGPUSampler Handle = nullptr;
    std::uint64_t Id = 0u;
};

struct GpuResourceBinding
{
    enum class Kind : std::uint8_t
    {
        Buffer,
        TextureView,
        Sampler
    };

    Kind Type = Kind::Buffer;
    std::uint64_t Id = 0u;
    WGPUBuffer Buffer = nullptr;
    WGPUTextureView TextureView = nullptr;
    WGPUSampler Sampler = nullptr;

    static GpuResourceBinding FromBuffer(const GpuBuffer& b) noexcept
    {
        return GpuResourceBinding{Kind::Buffer, b.Id, b.Handle, nullptr, nullptr};
    }
    static GpuResourceBinding FromTexture(const GpuTexture& t) noexcept
    {
        return GpuResourceBinding{Kind::TextureView, t.ViewId, nullptr, t.DefaultView, nullptr};
    }
    static GpuResourceBinding FromSampler(const GpuSampler& s) noexcept
    {
        return GpuResourceBinding{Kind::Sampler, s.Id, nullptr, nullptr, s.Handle};
    }
};

using GpuResourceMap = std::unordered_map<std::string, GpuResourceBinding>;

struct GpuProgram
{
    std::vector<std::vector<WgslBindingSlot>> SlotsByGroup;
    std::vector<WGPUBindGroupLayout> BindGroupLayouts;
    WGPUPipelineLayout PipelineLayout = nullptr;
    std::unordered_map<std::string, WGPUBindGroup> BindGroupCache;
    std::string Label;

    ~GpuProgram();
    GpuProgram() = default;
    GpuProgram(const GpuProgram&) = delete;
    GpuProgram& operator=(const GpuProgram&) = delete;
};

struct GpuKernel : GpuProgram
{
    WGPUComputePipeline Pipeline = nullptr;
    std::array<std::uint32_t, 3> WorkgroupSize{1u, 1u, 1u};

    ~GpuKernel();
};

struct GpuDraw : GpuProgram
{
    WGPURenderPipeline Pipeline = nullptr;

    ~GpuDraw();
};

struct GpuColorTargetDesc
{
    WGPUTextureFormat Format = WGPUTextureFormat_RGBA16Float;
    RenderBlendMode Blend = RenderBlendMode::None;
};

struct GpuRenderOptions
{
    std::string_view VertexEntry;
    std::string_view FragmentEntry = "main";
    ShaderConstantList Constants;
    bool TriangleStrip = false;
    bool UseDepth = false;
};

struct GpuNativeMetalTextureInfo
{
    void* NativeDevice = nullptr;
    void* NativeQueue = nullptr;
    void* NativeTexture = nullptr;
    std::uint32_t Width = 0u;
    std::uint32_t Height = 0u;
};

class IntertidalGpu
{
public:
    IntertidalGpu();
    ~IntertidalGpu();
    IntertidalGpu(const IntertidalGpu&) = delete;
    IntertidalGpu& operator=(const IntertidalGpu&) = delete;

    bool Initialize(const std::filesystem::path& shadersDir, std::string* outError = nullptr);
    void Shutdown();
    bool IsInitialized() const noexcept { return m_Device != nullptr && m_Queue != nullptr; }

    WGPUDevice Device() const noexcept { return m_Device; }
    WGPUQueue Queue() const noexcept { return m_Queue; }
    const WGPULimits& Limits() const noexcept { return m_Limits; }
    bool HasTimestamps() const noexcept { return m_HasTimestamps; }
    const ShaderLibrary& Shaders() const noexcept { return m_Shaders; }

    GpuBuffer CreateStorageBuffer(std::string_view label, std::uint64_t bytes,
                                  WGPUBufferUsage extraUsage = WGPUBufferUsage_None);
    GpuBuffer CreateUniformBuffer(std::string_view label, std::uint64_t bytes);
    void DestroyBuffer(GpuBuffer& buffer);

    GpuTexture CreateTexture2D(std::string_view label, std::uint32_t width, std::uint32_t height,
                               WGPUTextureFormat format, WGPUTextureUsage usage);
    GpuTexture CreateTexture3D(std::string_view label, std::uint32_t width, std::uint32_t height,
                               std::uint32_t depth, WGPUTextureFormat format, WGPUTextureUsage usage);
    void DestroyTexture(GpuTexture& texture);

    GpuSampler CreateLinearClampSampler(std::string_view label);
    void DestroySampler(GpuSampler& sampler);

    void WriteBuffer(const GpuBuffer& buffer, std::uint64_t offset, const void* data, std::uint64_t size);
    WGPUCommandEncoder CreateCommandEncoder(std::string_view label = {});
    void Submit(WGPUCommandEncoder encoder);
    void Poll(bool waitForWork);
    void WaitForLastSubmission();

    std::unique_ptr<GpuKernel> CompileCompute(const std::vector<std::string_view>& shaders,
                                              std::string_view entryPoint = "main",
                                              const ShaderConstantList& constants = {},
                                              std::string* outError = nullptr);
    std::unique_ptr<GpuKernel> CompileComputeFromSource(std::string_view label,
                                                        const std::string& wgslCode,
                                                        std::string_view entryPoint = "main",
                                                        const ShaderConstantList& constants = {},
                                                        std::string* outError = nullptr);
    std::unique_ptr<GpuDraw> CompileRender(const std::vector<std::string_view>& shaders,
                                           const std::vector<GpuColorTargetDesc>& targets,
                                           const GpuRenderOptions& options = {},
                                           std::string* outError = nullptr);
    std::unique_ptr<GpuDraw> CompileRenderFromSource(std::string_view label,
                                                     const std::string& wgslCode,
                                                     const std::vector<GpuColorTargetDesc>& targets,
                                                     const GpuRenderOptions& options = {},
                                                     std::string* outError = nullptr);

    bool BindCompute(WGPUComputePassEncoder pass, GpuProgram& program, const GpuResourceMap& resources,
                     std::string* outError = nullptr);
    bool BindRender(WGPURenderPassEncoder pass, GpuProgram& program, const GpuResourceMap& resources,
                    std::string* outError = nullptr);
    void ForgetBindGroups(GpuProgram& program);

    void Run(WGPUComputePassEncoder pass, GpuKernel& kernel, const GpuResourceMap& resources,
             const std::array<std::uint32_t, 3>& items);
    void RunIndirect(WGPUComputePassEncoder pass, GpuKernel& kernel, const GpuResourceMap& resources,
                     const GpuBuffer& argsBuffer, std::uint64_t offset = 0u);

    // Synchronous RGBA8 texture readback (tightly packed width * height * 4 bytes).
    bool ReadbackTextureRgba8(const GpuTexture& texture, std::vector<std::uint8_t>& outPixels);

    // Synchronous linear HDR (RGBA16F, 8 B/px) + ray-distance (R32F, 4 B/px) readback in one submit.
    bool ReadbackTexturesHdrAndDepth(const GpuTexture& hdrTex,
                                     std::vector<std::uint8_t>& outHdrRgba16f,
                                     const GpuTexture& depthTex,
                                     std::vector<std::uint8_t>& outDepthR32f);

    // Synchronous small buffer readback for diagnostics/tests.
    bool ReadbackBufferBytes(const GpuBuffer& buffer, std::uint64_t offset, std::uint64_t size,
                             std::vector<std::uint8_t>& outBytes);

    // Double-buffered non-blocking RGBA8 texture readback for live UI viewport presentation.
    bool EnqueueAsyncReadback(const GpuTexture& texture);
    bool TryConsumeAsyncReadback(std::vector<std::uint8_t>& outPixels,
                                 std::uint32_t& outWidth, std::uint32_t& outHeight);

    bool TryGetNativeMetalTextureInfo(const GpuTexture& texture, GpuNativeMetalTextureInfo& outInfo);

    std::vector<std::string> DrainErrors();
    std::string LastError() const;

private:
    struct ReadbackSlot
    {
        WGPUBuffer Buffer = nullptr;
        std::uint64_t BufferSize = 0u;
        std::uint32_t Width = 0u;
        std::uint32_t Height = 0u;
        std::uint32_t RowPitch = 0u;
        std::uint64_t SubmitSeq = 0u;
        bool MapPending = false;
        bool MapReady = false;
        bool Mapped = false;
        WGPUMapAsyncStatus MapStatus = WGPUMapAsyncStatus_Success;
    };

    WGPUShaderModule GetOrCreateShaderModule(const std::string& label, const std::string& code,
                                             std::string* outError);
    bool BuildProgramMetadata(GpuProgram& program, const std::string& code, WGPUShaderStage visibility,
                              std::string* outError);
    WGPUBindGroup GetOrCreateBindGroup(GpuProgram& program, std::size_t groupIndex,
                                       const GpuResourceMap& resources, std::string* outError);
    void ResetReadbackSlot(int idx, bool unmapIfMapped);

    ShaderLibrary m_Shaders;
    WGPUInstance m_Instance = nullptr;
    WGPUAdapter m_Adapter = nullptr;
    WGPUDevice m_Device = nullptr;
    WGPUQueue m_Queue = nullptr;
    WGPULimits m_Limits = WGPU_LIMITS_INIT;
    bool m_HasTimestamps = false;

    std::uint64_t m_NextResourceId = 1u;
    std::unordered_map<std::string, WGPUShaderModule> m_ShaderModules;
    ReadbackSlot m_ReadbackSlots[2]{};
    std::uint64_t m_ReadbackSeq = 0u;
    WGPUBuffer m_SceneColorReadbackBuf = nullptr;
    std::uint64_t m_SceneColorReadbackSize = 0u;
    WGPUBuffer m_SceneDepthReadbackBuf = nullptr;
    std::uint64_t m_SceneDepthReadbackSize = 0u;
    WGPUSubmissionIndex m_LastSubmissionIndex = 0u;
    bool m_HasSubmissionIndex = false;

    mutable std::mutex m_ErrorMutex;
    std::vector<std::string> m_PendingErrors;
    std::string m_LastError;
};

#endif // GE_INTERTIDAL_HAS_WGPU

} // namespace GameEngine::Intertidal
