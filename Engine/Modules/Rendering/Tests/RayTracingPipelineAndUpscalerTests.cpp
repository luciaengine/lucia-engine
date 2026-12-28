#include <gtest/gtest.h>

#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Passes/NextGenRenderOptions.h"
#include "Rendering/RayTracing/RayTracingPipeline.h"
#include "Rendering/Upscaling/FrameGenAndUpscalerHooks.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace
{
using namespace GameEngine::Rendering;

RayTracingPipelineCapabilities MakeRtCaps()
{
    RayTracingPipelineCapabilities caps{};
    caps.SupportsRayQuery = true;
    caps.SupportsRayTracingPipeline = true;
    caps.SupportsShaderExecutionReordering = false;
    caps.SupportsOpacityMicromap = false;
    caps.ShaderGroupHandleSize = 32u;
    caps.ShaderGroupHandleAlignment = 32u;
    caps.ShaderGroupBaseAlignment = 64u;
    caps.MaxRayRecursionDepth = 4u;
    caps.MaxDispatchRaysDimension = 4096u;
    return caps;
}

RayTracingShaderStageDesc MakeStage(RayTracingShaderStage stage, const char* entryPoint = "main")
{
    RayTracingShaderStageDesc desc{};
    desc.Stage = stage;
    desc.SpirvBytecode = {0x03u, 0x02u, 0x23u, 0x07u};
    desc.EntryPoint = entryPoint;
    return desc;
}

RayTracingPipelineDesc MakeValidPipelineDesc()
{
    RayTracingPipelineDesc desc{};
    desc.Stages = {
        MakeStage(RayTracingShaderStage::RayGen),
        MakeStage(RayTracingShaderStage::Miss),
        MakeStage(RayTracingShaderStage::ClosestHit),
        MakeStage(RayTracingShaderStage::AnyHit),
        MakeStage(RayTracingShaderStage::Intersection),
        MakeStage(RayTracingShaderStage::Callable),
    };

    RayTracingShaderGroupDesc rayGen{};
    rayGen.Type = RayTracingShaderGroupType::General;
    rayGen.GeneralShader = 0u;

    RayTracingShaderGroupDesc miss{};
    miss.Type = RayTracingShaderGroupType::General;
    miss.GeneralShader = 1u;

    RayTracingShaderGroupDesc triHit{};
    triHit.Type = RayTracingShaderGroupType::TrianglesHitGroup;
    triHit.ClosestHitShader = 2u;
    triHit.AnyHitShader = 3u;

    RayTracingShaderGroupDesc procHit{};
    procHit.Type = RayTracingShaderGroupType::ProceduralHitGroup;
    procHit.ClosestHitShader = 2u;
    procHit.IntersectionShader = 4u;

    RayTracingShaderGroupDesc callable{};
    callable.Type = RayTracingShaderGroupType::General;
    callable.GeneralShader = 5u;

    desc.Groups = {rayGen, miss, triHit, procHit, callable};
    desc.MaxRayRecursionDepth = 2u;
    desc.PushConstantSize = 16u;
    desc.PushConstantStagesMask = kShaderStageRayGen | kShaderStageClosestHit;
    desc.DebugName = "TestRtPipeline";
    return desc;
}

// Minimal stub implementing only pre-existing pure virtuals to verify the new RT
// hooks remain strictly non-breaking with safe unsupported defaults.
class StubCommandList final : public CommandList
{
  public:
    using CommandList::Draw;
    using CommandList::DrawIndexed;

    void Begin() override {}
    void End() override {}
    void SetPipeline(PipelineHandle) override {}
    void SetVertexBuffer(BufferHandle, uint32_t) override {}
    void SetIndexBuffer(BufferHandle, IndexType) override {}
    void SetConstants(uint32_t, size_t, const void*) override {}
    void SetConstants(uint32_t, uint32_t, size_t, const void*) override {}
    bool SetPushConstantsByName(const char*, const void*, size_t, uint32_t) override { return false; }
    bool SetPushConstantsById(uint32_t, const void*, size_t, uint32_t) override { return false; }
    void BindDescriptorSet(uint32_t, DescriptorSetHandle, PipelineHandle) override {}
    void Draw(uint32_t, uint32_t) override {}
    void DrawIndexed(uint32_t, uint32_t) override {}
    void DrawMeshTasks(uint32_t) override {}
    void DrawIndirect(BufferHandle, uint32_t, uint32_t) override {}
    void DrawIndexedIndirect(BufferHandle, uint32_t, uint32_t) override {}
    void DrawIndexedIndirectCount(BufferHandle, BufferHandle, uint32_t, uint32_t, size_t, size_t) override {}
    void Dispatch(uint32_t, uint32_t, uint32_t) override {}
    void DispatchIndirect(BufferHandle, size_t) override {}
    void CopyBuffer(BufferHandle, BufferHandle, size_t, size_t, size_t) override {}
    void CopyTexture(TextureHandle, TextureHandle) override {}
    void CopyTextureLayer(TextureHandle, uint32_t, TextureHandle, uint32_t) override {}
    void FillBuffer(BufferHandle, size_t, size_t, uint32_t) override {}
    void CopyTextureToBuffer(TextureHandle, BufferHandle, uint32_t, uint32_t, uint32_t, uint32_t, size_t, size_t) override {}
    void CopyTextureSubresourceToBuffer(TextureHandle, uint32_t, uint32_t, BufferHandle, uint32_t, uint32_t,
                                        uint32_t, uint32_t, size_t, size_t, uint32_t, size_t) override {}
    void ClearColorImageSubresource(TextureHandle, uint32_t, uint32_t, const GameEngine::ColorLinear&) override {}
    void CopyBufferToTextureSubresource(BufferHandle, TextureHandle, uint32_t, uint32_t, uint32_t, uint32_t,
                                        size_t, size_t, uint32_t, size_t, uint32_t, uint32_t, ResourceState) override {}
    void BlitImageMip(TextureHandle, uint32_t, uint32_t, uint32_t) override {}
    void BeginRenderPass(const RenderPassDesc&) override {}
    void EndRenderPass() override {}
    void SetViewport(float, float, float, float) override {}
    void SetScissor(uint32_t, uint32_t, uint32_t, uint32_t) override {}
    void SetDepthBounds(float, float) override {}
    void Barrier(const ResourceBarrier&) override {}
    void BarrierBatch(const std::vector<ResourceBarrier>&) override {}
    void BeginEvent(const char*) override {}
    void EndEvent() override {}
    void SetMarker(const char*) override {}
    void GetTextureSize(TextureHandle, uint32_t& outWidth, uint32_t& outHeight) override
    {
        outWidth = 0u;
        outHeight = 0u;
    }
};

class StubDevice final : public IDevice
{
  public:
    using IDevice::Present;

    bool Initialize(const DeviceDesc&) override { return true; }
    void Shutdown() override {}
    const RenderingDeviceCapabilities& GetCapabilities() const override { return m_Caps; }
    GraphicsAPI GetAPI() const override { return GraphicsAPI::Vulkan; }
    uint32_t GetPipelinePushConstantRangeCount(PipelineHandle) const override { return 0u; }
    bool GetPipelinePushConstantRangeInfo(PipelineHandle, uint32_t, PushConstantRangeInfo&) const override { return false; }
    bool FindPipelinePushConstantRangeId(PipelineHandle, const char*, uint32_t&) const override { return false; }
    uint32_t GetGraphicsQueueFamilyIndex() const override { return 0u; }
    uint32_t GetComputeQueueFamilyIndex() const override { return 0u; }
    uint32_t GetTransferQueueFamilyIndex() const override { return 0u; }
    bool GetPipelinePushConstantInfo(PipelineHandle, PipelinePushConstantInfo&) const override { return false; }
    BufferHandle CreateBuffer(const BufferDesc&) override { return INVALID_BUFFER_HANDLE; }
    TextureHandle CreateTexture(const TextureDesc&) override { return INVALID_TEXTURE_HANDLE; }
    SamplerHandle CreateSampler(const SamplerDesc&) override { return INVALID_HANDLE; }
    PipelineHandle CreateConcreteGraphicsPipeline(const GraphicsPipelineDesc&, const PipelineFormatKey&) override
    {
        return INVALID_HANDLE;
    }
    PipelineHandle CreateConcreteComputePipeline(const ComputePipelineDesc&) override { return INVALID_HANDLE; }
    void DestroyBuffer(BufferHandle) override {}
    void DestroyTexture(TextureHandle) override {}
    void DestroySampler(SamplerHandle) override {}
    void DestroyPipeline(PipelineHandle) override {}
    void* MapBuffer(BufferHandle) override { return nullptr; }
    void UnmapBuffer(BufferHandle) override {}
    void UpdateBuffer(BufferHandle, size_t, size_t, const void*) override {}
    std::unique_ptr<CommandList> CreateCommandList(QueueType) override
    {
        return std::make_unique<StubCommandList>();
    }
    void ExecuteCommandLists(const std::vector<CommandList*>&) override {}
    void WaitForIdle() override {}
    bool BeginFrame() override { return false; }
    void Present() override {}
    WindowTargetHandle CreateWindowTarget(void*, uint32_t, uint32_t) override { return INVALID_HANDLE; }
    bool DestroyWindowTarget(WindowTargetHandle) override { return false; }
    bool SetActiveWindowTarget(WindowTargetHandle) override { return false; }
    WindowTargetHandle GetActiveWindowTarget() const override { return INVALID_HANDLE; }
    bool RecreateWindowTargetSwapchain(WindowTargetHandle, uint32_t, uint32_t) override { return false; }
    bool GetWindowTargetSize(WindowTargetHandle, uint32_t& outW, uint32_t& outH) const override
    {
        outW = 0u;
        outH = 0u;
        return false;
    }
    bool AcquireNextImage(uint32_t&) override { return false; }
    bool PresentImage(uint32_t) override { return false; }
    uint32_t GetSwapchainImageCount() const override { return 0u; }
    TextureHandle GetSwapchainImage(uint32_t) const override { return INVALID_TEXTURE_HANDLE; }
    IQueryPool* GetQueryPool() override { return nullptr; }
    TextureHandle GetCurrentSwapchainImageHandle() override { return INVALID_TEXTURE_HANDLE; }
    DescriptorSetHandle CreateDescriptorSet(const DescriptorSetDesc&) override { return INVALID_HANDLE; }
    void UpdateDescriptorSet(DescriptorSetHandle, const DescriptorSetUpdate&) override {}
    void DestroyDescriptorSet(DescriptorSetHandle) override {}
    bool IsTextureFormatSupported(TextureFormat, uint32_t) const override { return false; }

  private:
    RenderingDeviceCapabilities m_Caps{};
};

class FakeUpscalerProvider final : public ITemporalUpscalerProvider
{
  public:
    FakeUpscalerProvider(TemporalUpscalerBackend backend, bool available)
        : m_Backend(backend), m_Available(available) {}

    TemporalUpscalerBackend GetBackend() const override { return m_Backend; }
    TemporalUpscalerProviderCapabilities GetCapabilities() const override
    {
        TemporalUpscalerProviderCapabilities caps{};
        caps.Backend = m_Backend;
        caps.Available = m_Available;
        caps.SupportsHdr = true;
        caps.SupportsReactiveMask = (m_Backend == TemporalUpscalerBackend::Fsr);
        caps.ProviderName = std::string(ToString(m_Backend));
        return caps;
    }
    bool IsAvailable() const override { return m_Available; }
    std::unique_ptr<ITemporalUpscaler> CreateUpscaler(IDevice&, const TemporalUpscalerDesc&) override
    {
        return nullptr;
    }

  private:
    TemporalUpscalerBackend m_Backend;
    bool m_Available;
};

class FakeFrameGenProvider final : public IFrameGenerationProvider
{
  public:
    FakeFrameGenProvider(FrameGenerationBackend backend, bool available)
        : m_Backend(backend), m_Available(available) {}

    FrameGenerationBackend GetBackend() const override { return m_Backend; }
    FrameGenerationProviderCapabilities GetCapabilities() const override
    {
        FrameGenerationProviderCapabilities caps{};
        caps.Backend = m_Backend;
        caps.Available = m_Available;
        caps.SupportsHudlessInput = true;
        caps.MaxGeneratedFramesPerRealFrame = 1u;
        caps.ProviderName = std::string(ToString(m_Backend));
        return caps;
    }
    bool IsAvailable() const override { return m_Available; }
    std::unique_ptr<IFrameInterpolator> CreateInterpolator(IDevice&, const FrameInterpolatorDesc&) override
    {
        return nullptr;
    }

  private:
    FrameGenerationBackend m_Backend;
    bool m_Available;
};

UpscalerFrameValidationInput MakeValidUpscalerInput()
{
    UpscalerFrameValidationInput input{};
    input.RenderWidth = 1280u;
    input.RenderHeight = 720u;
    input.OutputWidth = 1920u;
    input.OutputHeight = 1080u;
    input.HasColor = true;
    input.HasDepth = true;
    input.HasMotionVectors = true;
    input.HasOutput = true;
    input.JitterX = 0.25f;
    input.JitterY = -0.25f;
    input.MotionVectorScaleX = 1.0f;
    input.MotionVectorScaleY = 1.0f;
    input.PreExposure = 1.0f;
    input.FrameTimeMs = 16.6f;
    input.CameraNearMeters = 0.1f;
    input.CameraFarMeters = 1000.0f;
    input.VerticalFovRadians = 1.0f;
    return input;
}

FrameGenFrameValidationInput MakeValidFrameGenInput()
{
    FrameGenFrameValidationInput input{};
    input.OutputWidth = 1920u;
    input.OutputHeight = 1080u;
    input.HasCurrentColor = true;
    input.HasPreviousColor = true;
    input.HasDepth = true;
    input.HasMotionVectors = true;
    input.HasOutput = true;
    input.HasHudlessColor = false;
    input.RequireHudlessColor = false;
    input.JitterX = 0.0f;
    input.JitterY = 0.0f;
    input.MotionVectorScaleX = 1.0f;
    input.MotionVectorScaleY = 1.0f;
    input.DeltaTimeSeconds = 1.0f / 60.0f;
    input.CameraNearMeters = 0.1f;
    input.CameraFarMeters = 1000.0f;
    input.VerticalFovRadians = 1.0f;
    return input;
}

} // namespace

TEST(RayTracingPipelineSbt, ComputesAlignedNonOverlappingRegionsWithExtraRecordData)
{
    const RayTracingPipelineCapabilities caps = MakeRtCaps();
    ShaderBindingTableCounts counts{};
    counts.RayGenCount = 2u;
    counts.MissCount = 3u;
    counts.HitGroupCount = 5u;
    counts.CallableCount = 1u;
    counts.ExtraRecordDataBytes = 12u; // 32 + 12 = 44 -> 64 (base/raygen), 64 (handle=32)

    ShaderBindingTableLayout layout{};
    std::string error;
    ASSERT_TRUE(ComputeShaderBindingTableLayout(caps, counts, layout, &error)) << error;

    EXPECT_EQ(layout.HandleSize, 32u);
    EXPECT_EQ(layout.HandleAlignment, 32u);
    EXPECT_EQ(layout.BaseAlignment, 64u);

    EXPECT_EQ(layout.RayGen.Offset, 0u);
    EXPECT_EQ(layout.RayGen.Stride, 64u);
    EXPECT_EQ(layout.RayGen.Size, 128u);
    EXPECT_EQ(layout.RayGen.EntryCount, 2u);
    EXPECT_EQ(layout.RayGen.Stride % caps.ShaderGroupBaseAlignment, 0u);

    EXPECT_EQ(layout.Miss.Offset % caps.ShaderGroupBaseAlignment, 0u);
    EXPECT_EQ(layout.Miss.Offset, 128u);
    EXPECT_EQ(layout.Miss.Stride, 64u);
    EXPECT_EQ(layout.Miss.Size, 192u);
    EXPECT_EQ(layout.Miss.EntryCount, 3u);

    EXPECT_EQ(layout.HitGroup.Offset % caps.ShaderGroupBaseAlignment, 0u);
    EXPECT_EQ(layout.HitGroup.Offset, 320u);
    EXPECT_EQ(layout.HitGroup.Stride, 64u);
    EXPECT_EQ(layout.HitGroup.Size, 320u);
    EXPECT_EQ(layout.HitGroup.EntryCount, 5u);

    EXPECT_EQ(layout.Callable.Offset % caps.ShaderGroupBaseAlignment, 0u);
    EXPECT_EQ(layout.Callable.Offset, 640u);
    EXPECT_EQ(layout.Callable.Stride, 64u);
    EXPECT_EQ(layout.Callable.Size, 64u);
    EXPECT_EQ(layout.Callable.EntryCount, 1u);

    EXPECT_EQ(layout.TotalSizeBytes, 704u);
    EXPECT_EQ(layout.TotalSizeBytes % caps.ShaderGroupBaseAlignment, 0u);
}

TEST(RayTracingPipelineSbt, ZeroOptionalCountsLeaveRegionsEmpty)
{
    RayTracingPipelineCapabilities caps = MakeRtCaps();
    caps.ShaderGroupHandleAlignment = 16u;
    caps.ShaderGroupBaseAlignment = 64u;
    caps.ShaderGroupHandleSize = 32u;

    ShaderBindingTableCounts counts{};
    counts.RayGenCount = 1u;

    ShaderBindingTableLayout layout{};
    ASSERT_TRUE(ComputeShaderBindingTableLayout(caps, counts, layout));
    EXPECT_EQ(layout.RayGen.Offset, 0u);
    EXPECT_EQ(layout.RayGen.Stride, 64u);
    EXPECT_EQ(layout.RayGen.Size, 64u);
    EXPECT_EQ(layout.Miss.Size, 0u);
    EXPECT_EQ(layout.HitGroup.Size, 0u);
    EXPECT_EQ(layout.Callable.Size, 0u);
    EXPECT_EQ(layout.TotalSizeBytes, 64u);
}

TEST(RayTracingPipelineSbt, RejectsInvalidAlignmentsCountsAndOverflows)
{
    ShaderBindingTableLayout layout{};
    std::string error;

    RayTracingPipelineCapabilities caps = MakeRtCaps();
    ShaderBindingTableCounts counts{};
    counts.RayGenCount = 1u;

    caps.ShaderGroupHandleSize = 0u;
    EXPECT_FALSE(ComputeShaderBindingTableLayout(caps, counts, layout, &error));

    caps = MakeRtCaps();
    caps.ShaderGroupHandleAlignment = 24u;
    EXPECT_FALSE(ComputeShaderBindingTableLayout(caps, counts, layout, &error));

    caps = MakeRtCaps();
    caps.ShaderGroupBaseAlignment = 48u;
    EXPECT_FALSE(ComputeShaderBindingTableLayout(caps, counts, layout, &error));

    caps = MakeRtCaps();
    caps.ShaderGroupBaseAlignment = 16u;
    caps.ShaderGroupHandleAlignment = 32u;
    EXPECT_FALSE(ComputeShaderBindingTableLayout(caps, counts, layout, &error));

    caps = MakeRtCaps();
    counts.RayGenCount = 0u;
    EXPECT_FALSE(ComputeShaderBindingTableLayout(caps, counts, layout, &error));

    // Record byte size overflow: handleSize + extraRecordData > UINT64_MAX not reachable in u32,
    // verify stride * count and offset + size overflows instead.
    caps.ShaderGroupHandleSize = 0xFFFFFFFFu;
    caps.ShaderGroupHandleAlignment = 0x80000000u;
    caps.ShaderGroupBaseAlignment = 0x80000000u;
    counts.ExtraRecordDataBytes = 0xFFFFFFFFu;
    counts.RayGenCount = 0x80000000u; // stride = 2^33, count = 2^31 -> 2^64 overflow
    EXPECT_FALSE(ComputeShaderBindingTableLayout(caps, counts, layout, &error));

    counts.RayGenCount = 0x7FFFFFFFu;
    counts.MissCount = 2u; // offset + miss size overflows uint64_t
    EXPECT_FALSE(ComputeShaderBindingTableLayout(caps, counts, layout, &error));
}

TEST(RayTracingPipelineValidation, AcceptsValidDescAndRejectsMalformedDescriptors)
{
    const RayTracingPipelineCapabilities caps = MakeRtCaps();
    std::string error;

    const RayTracingPipelineDesc valid = MakeValidPipelineDesc();
    EXPECT_TRUE(ValidateRayTracingPipelineDesc(valid, caps, &error)) << error;

    {
        RayTracingPipelineDesc missingRayGen = valid;
        missingRayGen.Groups.erase(missingRayGen.Groups.begin());
        EXPECT_FALSE(ValidateRayTracingPipelineDesc(missingRayGen, caps, &error));
    }
    {
        RayTracingPipelineDesc badIndex = valid;
        badIndex.Groups[1].GeneralShader = 99u;
        EXPECT_FALSE(ValidateRayTracingPipelineDesc(badIndex, caps, &error));
    }
    {
        RayTracingPipelineDesc wrongStage = valid;
        wrongStage.Groups[1].GeneralShader = 2u; // ClosestHit in General group
        EXPECT_FALSE(ValidateRayTracingPipelineDesc(wrongStage, caps, &error));
    }
    {
        RayTracingPipelineDesc badTriHit = valid;
        badTriHit.Groups[2].IntersectionShader = 4u;
        EXPECT_FALSE(ValidateRayTracingPipelineDesc(badTriHit, caps, &error));
    }
    {
        RayTracingPipelineDesc badProcHit = valid;
        badProcHit.Groups[3].IntersectionShader = kInvalidRayTracingShaderIndex;
        EXPECT_FALSE(ValidateRayTracingPipelineDesc(badProcHit, caps, &error));
    }
    {
        RayTracingPipelineDesc tooDeep = valid;
        tooDeep.MaxRayRecursionDepth = caps.MaxRayRecursionDepth + 1u;
        EXPECT_FALSE(ValidateRayTracingPipelineDesc(tooDeep, caps, &error));
    }
    {
        RayTracingPipelineDesc zeroDepth = valid;
        zeroDepth.MaxRayRecursionDepth = 0u;
        EXPECT_FALSE(ValidateRayTracingPipelineDesc(zeroDepth, caps, &error));
    }
    {
        RayTracingPipelineDesc unalignedSpirv = valid;
        unalignedSpirv.Stages[0].SpirvBytecode.push_back(0xFFu);
        EXPECT_FALSE(ValidateRayTracingPipelineDesc(unalignedSpirv, caps, &error));
    }
    {
        RayTracingPipelineDesc unalignedPush = valid;
        unalignedPush.PushConstantSize = 14u;
        EXPECT_FALSE(ValidateRayTracingPipelineDesc(unalignedPush, caps, &error));
    }
    {
        RayTracingPipelineCapabilities brokenCaps = caps;
        brokenCaps.MaxRayRecursionDepth = 0u;
        EXPECT_FALSE(ValidateRayTracingPipelineDesc(valid, brokenCaps, &error));
    }
}

TEST(RayTracingPipelineFallback, NullPipelineAndDefaultDeviceReturnUnsupported)
{
    NullRayTracingPipeline nullPipeline;
    EXPECT_FALSE(nullPipeline.IsValid());
    EXPECT_EQ(nullPipeline.GetShaderGroupCount(), 0u);
    EXPECT_EQ(nullPipeline.GetShaderGroupHandleSize(), 0u);
    std::array<uint8_t, 32> scratch{};
    EXPECT_FALSE(nullPipeline.GetShaderGroupHandles(0u, 1u, scratch));
    EXPECT_EQ(nullPipeline.GetDefaultSbtLayout().TotalSizeBytes, 0u);

    StubDevice device;
    const RayTracingPipelineCapabilities caps = device.GetRayTracingPipelineCapabilities();
    EXPECT_FALSE(caps.SupportsRayQuery);
    EXPECT_FALSE(caps.SupportsRayTracingPipeline);
    EXPECT_FALSE(caps.SupportsShaderExecutionReordering);
    EXPECT_FALSE(caps.SupportsOpacityMicromap);
    EXPECT_EQ(device.CreateRayTracingPipeline(MakeValidPipelineDesc()), nullptr);

    auto cmd = device.CreateCommandList(IDevice::QueueType::Graphics);
    ASSERT_NE(cmd, nullptr);
    cmd->BindRayTracingPipeline(&nullPipeline);
    DispatchRaysDesc dispatch{};
    dispatch.Width = 1u;
    dispatch.Height = 1u;
    cmd->TraceRays(dispatch);
}

TEST(UpscalerAndFrameGenHooks, ResolvesFallbackChainsDeterministically)
{
    UpscalingProviderRegistry registry;

    // Empty registry always falls back to BuiltInTaa / None.
    EXPECT_EQ(registry.ResolveTemporalUpscalerBackend(TemporalUpscalerBackend::Xess),
              TemporalUpscalerBackend::BuiltInTaa);
    EXPECT_EQ(registry.ResolveFrameGenerationBackend(FrameGenerationBackend::FsrFrameGen),
              FrameGenerationBackend::None);
    EXPECT_TRUE(registry.QueryUpscalerCapabilities(TemporalUpscalerBackend::BuiltInTaa).Available);
    EXPECT_FALSE(registry.QueryUpscalerCapabilities(TemporalUpscalerBackend::Xess).Available);

    // Xess unavailable, Fsr available -> falls back to Fsr.
    registry.RegisterUpscalerProvider(std::make_shared<FakeUpscalerProvider>(TemporalUpscalerBackend::Xess, false));
    registry.RegisterUpscalerProvider(std::make_shared<FakeUpscalerProvider>(TemporalUpscalerBackend::Fsr, true));
    const auto xessFallback = registry.SelectUpscalerProvider(TemporalUpscalerBackend::Xess);
    EXPECT_EQ(xessFallback.SelectedBackend, TemporalUpscalerBackend::Fsr);
    ASSERT_NE(xessFallback.Provider, nullptr);
    EXPECT_EQ(xessFallback.Provider->GetBackend(), TemporalUpscalerBackend::Fsr);

    // Fsr removed -> falls back cleanly to BuiltInTaa.
    registry.UnregisterUpscalerProvider(TemporalUpscalerBackend::Fsr);
    EXPECT_EQ(registry.ResolveTemporalUpscalerBackend(TemporalUpscalerBackend::Xess),
              TemporalUpscalerBackend::BuiltInTaa);

    // Xess available -> selected directly.
    registry.RegisterUpscalerProvider(std::make_shared<FakeUpscalerProvider>(TemporalUpscalerBackend::Xess, true));
    EXPECT_EQ(registry.ResolveTemporalUpscalerBackend(TemporalUpscalerBackend::Xess),
              TemporalUpscalerBackend::Xess);

    // Frame-gen fallback: FsrFrameGen unavailable -> MetalFxFrameGen available -> None when removed.
    registry.RegisterFrameGenProvider(
        std::make_shared<FakeFrameGenProvider>(FrameGenerationBackend::FsrFrameGen, false));
    registry.RegisterFrameGenProvider(
        std::make_shared<FakeFrameGenProvider>(FrameGenerationBackend::MetalFxFrameGen, true));
    EXPECT_EQ(registry.ResolveFrameGenerationBackend(FrameGenerationBackend::FsrFrameGen),
              FrameGenerationBackend::MetalFxFrameGen);
    registry.UnregisterFrameGenProvider(FrameGenerationBackend::MetalFxFrameGen);
    EXPECT_EQ(registry.ResolveFrameGenerationBackend(FrameGenerationBackend::FsrFrameGen),
              FrameGenerationBackend::None);

    EXPECT_EQ(FromFrameGenerationMode(Passes::FrameGenerationMode::Off), FrameGenerationBackend::None);
    EXPECT_EQ(FromFrameGenerationMode(Passes::FrameGenerationMode::MetalFX),
              FrameGenerationBackend::MetalFxFrameGen);
}

TEST(UpscalerAndFrameGenHooks, ValidatesTemporalUpscalerAndFrameGenInputs)
{
    EXPECT_TRUE(ValidateTemporalUpscalerInputs(MakeValidUpscalerInput()).Valid);

    {
        auto bad = MakeValidUpscalerInput();
        bad.RenderWidth = 0u;
        EXPECT_FALSE(ValidateTemporalUpscalerInputs(bad).Valid);
    }
    {
        auto bad = MakeValidUpscalerInput();
        bad.RenderWidth = 2560u;
        EXPECT_FALSE(ValidateTemporalUpscalerInputs(bad).Valid);
    }
    {
        auto bad = MakeValidUpscalerInput();
        bad.JitterX = std::numeric_limits<float>::quiet_NaN();
        EXPECT_FALSE(ValidateTemporalUpscalerInputs(bad).Valid);
    }
    {
        auto bad = MakeValidUpscalerInput();
        bad.JitterY = std::numeric_limits<float>::infinity();
        EXPECT_FALSE(ValidateTemporalUpscalerInputs(bad).Valid);
    }
    {
        auto bad = MakeValidUpscalerInput();
        bad.HasDepth = false;
        EXPECT_FALSE(ValidateTemporalUpscalerInputs(bad).Valid);
    }
    {
        auto bad = MakeValidUpscalerInput();
        bad.HasMotionVectors = false;
        EXPECT_FALSE(ValidateTemporalUpscalerInputs(bad).Valid);
    }
    {
        auto bad = MakeValidUpscalerInput();
        bad.PreExposure = 0.0f;
        EXPECT_FALSE(ValidateTemporalUpscalerInputs(bad).Valid);
    }

    EXPECT_TRUE(ValidateFrameGenerationInputs(MakeValidFrameGenInput()).Valid);
    {
        auto bad = MakeValidFrameGenInput();
        bad.RequireHudlessColor = true;
        bad.HasHudlessColor = false;
        EXPECT_FALSE(ValidateFrameGenerationInputs(bad).Valid);

        bad.HasHudlessColor = true;
        EXPECT_TRUE(ValidateFrameGenerationInputs(bad).Valid);
    }
    {
        auto bad = MakeValidFrameGenInput();
        bad.OutputHeight = 0u;
        EXPECT_FALSE(ValidateFrameGenerationInputs(bad).Valid);
    }
    {
        auto bad = MakeValidFrameGenInput();
        bad.HasPreviousColor = false;
        EXPECT_FALSE(ValidateFrameGenerationInputs(bad).Valid);
    }
    {
        auto bad = MakeValidFrameGenInput();
        bad.DeltaTimeSeconds = -0.01f;
        EXPECT_FALSE(ValidateFrameGenerationInputs(bad).Valid);
    }
}

namespace
{
class FakeRayTracingPipeline final : public IRayTracingPipeline
{
  public:
    FakeRayTracingPipeline(uint32_t groupCount, uint32_t handleSize)
        : m_GroupCount(groupCount), m_HandleSize(handleSize), m_Handles(static_cast<size_t>(groupCount) * handleSize)
    {
        for (uint32_t g = 0; g < groupCount; ++g)
        {
            for (uint32_t b = 0; b < handleSize; ++b)
            {
                m_Handles[static_cast<size_t>(g) * handleSize + b] = static_cast<uint8_t>((g + 1u) * 16u + (b & 0x0Fu));
            }
        }
    }

    bool IsValid() const override { return true; }
    uint32_t GetShaderGroupCount() const override { return m_GroupCount; }
    uint32_t GetShaderGroupHandleSize() const override { return m_HandleSize; }
    bool GetShaderGroupHandles(uint32_t firstGroup,
                               uint32_t groupCount,
                               std::span<uint8_t> outHandles) const override
    {
        if (static_cast<uint64_t>(firstGroup) + groupCount > m_GroupCount)
            return false;
        const size_t bytes = static_cast<size_t>(groupCount) * m_HandleSize;
        if (outHandles.size() < bytes)
            return false;
        std::memcpy(outHandles.data(), m_Handles.data() + static_cast<size_t>(firstGroup) * m_HandleSize, bytes);
        return true;
    }
    const ShaderBindingTableLayout& GetDefaultSbtLayout() const override { return m_Layout; }

  private:
    uint32_t m_GroupCount = 0u;
    uint32_t m_HandleSize = 0u;
    std::vector<uint8_t> m_Handles;
    ShaderBindingTableLayout m_Layout{};
};
} // namespace

TEST(RayTracingPipelineAndUpscalerTests, WriteShaderBindingTablePacksAlignedRegionsAndRejectsBadInputs)
{
    const RayTracingPipelineCapabilities caps = MakeRtCaps();
    ShaderBindingTableCounts counts{};
    counts.RayGenCount = 1u;
    counts.MissCount = 2u;
    counts.HitGroupCount = 1u;
    ShaderBindingTableLayout layout{};
    std::string err;
    ASSERT_TRUE(ComputeShaderBindingTableLayout(caps, counts, layout, &err)) << err;

    FakeRayTracingPipeline pipeline(4u, caps.ShaderGroupHandleSize);
    std::vector<uint8_t> sbt(static_cast<size_t>(layout.TotalSizeBytes), 0xCDu);
    const uint32_t rayGen[] = {0u};
    const uint32_t miss[] = {1u, 2u};
    const uint32_t hit[] = {3u};
    ASSERT_TRUE(WriteShaderBindingTable(pipeline, layout, rayGen, miss, hit, {}, sbt, &err)) << err;

    EXPECT_EQ(sbt[static_cast<size_t>(layout.RayGen.Offset)], 0x10u);
    EXPECT_EQ(sbt[static_cast<size_t>(layout.RayGen.Offset) + caps.ShaderGroupHandleSize], 0x00u);
    EXPECT_EQ(sbt[static_cast<size_t>(layout.Miss.Offset)], 0x20u);
    EXPECT_EQ(sbt[static_cast<size_t>(layout.Miss.Offset + layout.Miss.Stride)], 0x30u);
    EXPECT_EQ(sbt[static_cast<size_t>(layout.HitGroup.Offset)], 0x40u);

    // Undersized buffer and out-of-range group indices must fail cleanly.
    std::vector<uint8_t> tiny(8u, 0u);
    EXPECT_FALSE(WriteShaderBindingTable(pipeline, layout, rayGen, miss, hit, {}, tiny, &err));
    const uint32_t badHit[] = {9u};
    EXPECT_FALSE(WriteShaderBindingTable(pipeline, layout, rayGen, miss, hit, badHit, sbt, &err));
    EXPECT_FALSE(WriteShaderBindingTable(pipeline, layout, rayGen, miss, badHit, {}, sbt, &err));

    // ShaderBindingTable buffer usage flag must remain distinct from existing bits.
    EXPECT_NE(static_cast<uint32_t>(BufferUsage::ShaderBindingTable), 0u);
    EXPECT_EQ(static_cast<uint32_t>(BufferUsage::ShaderBindingTable & BufferUsage::AccelerationStructureStorage), 0u);

    // CommandList default RT descriptor bind must be a safe no-op on stubs.
    StubCommandList stubCmd;
    stubCmd.BindRayTracingDescriptorSet(0u, DescriptorSetHandle{});
}
