#include <gtest/gtest.h>

#include "Rendering/Core/AccelerationStructure.h"
#include "Rendering/Core/Device.h"
#include "Rendering/RayTracing/RayTracingPipeline.h"
#include "Source/DX12/DX12DescriptorHeap.h"
#include "Source/DX12/DX12DxilContract.h"
#include "Source/DX12/DX12Mappings.h"
#include "Source/DX12/DX12QueryPool.h"
#include "Source/DX12/DX12ShaderTranslator.h"
#include "Source/DX12/DX12UpscalerHooks.h"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace
{
using namespace GameEngine::Rendering;
using namespace GameEngine::Rendering::DX12;

void AppendU16LE(std::vector<uint8_t>& out, uint16_t value)
{
    out.push_back(static_cast<uint8_t>(value & 0xFFu));
    out.push_back(static_cast<uint8_t>((value >> 8u) & 0xFFu));
}

void AppendU32LE(std::vector<uint8_t>& out, uint32_t value)
{
    out.push_back(static_cast<uint8_t>(value & 0xFFu));
    out.push_back(static_cast<uint8_t>((value >> 8u) & 0xFFu));
    out.push_back(static_cast<uint8_t>((value >> 16u) & 0xFFu));
    out.push_back(static_cast<uint8_t>((value >> 24u) & 0xFFu));
}

void WriteU32LE(std::vector<uint8_t>& out, size_t offset, uint32_t value)
{
    out[offset + 0] = static_cast<uint8_t>(value & 0xFFu);
    out[offset + 1] = static_cast<uint8_t>((value >> 8u) & 0xFFu);
    out[offset + 2] = static_cast<uint8_t>((value >> 16u) & 0xFFu);
    out[offset + 3] = static_cast<uint8_t>((value >> 24u) & 0xFFu);
}

std::vector<uint8_t> BuildSyntheticDxilContainer(DxilShaderStage stage,
                                                 uint32_t smMajor,
                                                 uint32_t smMinor,
                                                 bool includeReflectionChunk = true,
                                                 uint32_t overridePartFourCC = kDxilChunkFourCC,
                                                 uint32_t overrideProgramMagic = kDxilChunkFourCC)
{
    std::vector<uint8_t> dxilPayload;
    const uint32_t bitcodeBytes = 16u;
    const uint32_t programBytes = kDxilProgramHeaderBytes + bitcodeBytes;
    const uint32_t programVersion =
        (static_cast<uint32_t>(stage) << 16u) | ((smMajor & 0xFu) << 4u) | (smMinor & 0xFu);

    AppendU32LE(dxilPayload, programVersion);
    AppendU32LE(dxilPayload, programBytes / 4u);
    AppendU32LE(dxilPayload, overrideProgramMagic);
    AppendU32LE(dxilPayload, 0x00010006u); // DXIL 1.6
    AppendU32LE(dxilPayload, 16u);         // Bitcode offset relative to dxilMagic (offset 8 -> 24)
    AppendU32LE(dxilPayload, bitcodeBytes);
    for (uint32_t i = 0; i < bitcodeBytes; ++i)
    {
        dxilPayload.push_back(static_cast<uint8_t>(0xA0u + i));
    }

    const uint32_t partCount = includeReflectionChunk ? 2u : 1u;
    std::vector<uint8_t> blob;
    AppendU32LE(blob, kDxbcMagic);
    for (uint32_t i = 0; i < 16u; ++i)
    {
        blob.push_back(static_cast<uint8_t>(i + 1u));
    }
    AppendU16LE(blob, static_cast<uint16_t>(kDxilContainerVersionMajor));
    AppendU16LE(blob, 0u);
    const size_t totalSizeOffset = blob.size();
    AppendU32LE(blob, 0u);
    AppendU32LE(blob, partCount);

    const size_t offsetTablePos = blob.size();
    for (uint32_t i = 0; i < partCount; ++i)
    {
        AppendU32LE(blob, 0u);
    }

    WriteU32LE(blob, offsetTablePos, static_cast<uint32_t>(blob.size()));
    AppendU32LE(blob, overridePartFourCC);
    AppendU32LE(blob, static_cast<uint32_t>(dxilPayload.size()));
    blob.insert(blob.end(), dxilPayload.begin(), dxilPayload.end());

    if (includeReflectionChunk)
    {
        WriteU32LE(blob, offsetTablePos + 4u, static_cast<uint32_t>(blob.size()));
        AppendU32LE(blob, kDxilReflectionFourCC);
        AppendU32LE(blob, 4u);
        AppendU32LE(blob, 0x12345678u);
    }

    WriteU32LE(blob, totalSizeOffset, static_cast<uint32_t>(blob.size()));
    return blob;
}

class ScopedEnvVar
{
  public:
    ScopedEnvVar(const char* name, const char* value) : m_Name(name)
    {
        if (const char* prev = std::getenv(name))
        {
            m_HadPrevious = true;
            m_Previous = prev;
        }
        Set(value);
    }

    ~ScopedEnvVar()
    {
        if (m_HadPrevious)
        {
            Set(m_Previous.c_str());
        }
        else
        {
            Unset();
        }
    }

    ScopedEnvVar(const ScopedEnvVar&) = delete;
    ScopedEnvVar& operator=(const ScopedEnvVar&) = delete;

  private:
    void Set(const char* value)
    {
#if defined(_WIN32)
        _putenv_s(m_Name, value ? value : "");
#else
        setenv(m_Name, value ? value : "", 1);
#endif
    }

    void Unset()
    {
#if defined(_WIN32)
        _putenv_s(m_Name, "");
#else
        unsetenv(m_Name);
#endif
    }

    const char* m_Name = nullptr;
    bool m_HadPrevious = false;
    std::string m_Previous;
};

} // namespace

TEST(DX12MappingsTests, TextureFormatRoundTripAndBlockSizes)
{
    constexpr std::array<TextureFormat, 12> kRoundTripFormats = {
        TextureFormat::RGBA8_UNORM,
        TextureFormat::RGBA8_SRGB,
        TextureFormat::BGRA8_UNORM,
        TextureFormat::BGRA8_SRGB,
        TextureFormat::R16G16B16A16_FLOAT,
        TextureFormat::R32G32B32A32_FLOAT,
        TextureFormat::D32_FLOAT,
        TextureFormat::D24_UNORM_S8_UINT,
        TextureFormat::D32_SFLOAT_S8_UINT,
        TextureFormat::BC1_UNORM,
        TextureFormat::BC7_UNORM,
        TextureFormat::BC7_SRGB,
    };

    for (TextureFormat fmt : kRoundTripFormats)
    {
        const DxgiFormatId dxgi = ToDxgiFormat(fmt);
        ASSERT_NE(dxgi, DxgiFormatId::Unknown);
        EXPECT_EQ(FromDxgiFormat(dxgi), fmt);
    }

    const FormatInfo rgba8 = GetFormatInfo(TextureFormat::RGBA8_UNORM);
    EXPECT_EQ(rgba8.BytesPerTexelOrBlock, 4u);
    EXPECT_FALSE(rgba8.IsCompressed);

    const FormatInfo bc1 = GetFormatInfo(TextureFormat::BC1_UNORM);
    EXPECT_EQ(bc1.BytesPerTexelOrBlock, 8u);
    EXPECT_EQ(bc1.BlockWidth, 4u);
    EXPECT_EQ(bc1.BlockHeight, 4u);
    EXPECT_TRUE(bc1.IsCompressed);

    const FormatInfo bc7 = GetFormatInfo(TextureFormat::BC7_UNORM);
    EXPECT_EQ(bc7.BytesPerTexelOrBlock, 16u);
    EXPECT_TRUE(bc7.IsCompressed);

    EXPECT_EQ(ToDxgiTypelessFormat(TextureFormat::D32_FLOAT), DxgiFormatId::R32Typeless);
    EXPECT_EQ(ToDxgiDepthSrvFormat(TextureFormat::D32_FLOAT), DxgiFormatId::R32Float);
    EXPECT_EQ(ToDxgiDepthDsvFormat(TextureFormat::D32_SFLOAT_S8_UINT), DxgiFormatId::D32FloatS8X24Uint);
    EXPECT_EQ(ToDxgiFormat(TextureFormat::ASTC_4x4_UNORM), DxgiFormatId::Unknown);
}

TEST(DX12MappingsTests, ResourceStatesEnhancedBarriersAndPipelineStates)
{
    EXPECT_EQ(ToDx12ResourceState(ResourceState::Common), ResourceStateBits::kCommon);
    EXPECT_EQ(ToDx12ResourceState(ResourceState::RenderTarget), ResourceStateBits::kRenderTarget);
    EXPECT_EQ(ToDx12ResourceState(ResourceState::DepthWrite), ResourceStateBits::kDepthWrite);
    EXPECT_EQ(ToDx12ResourceState(ResourceState::UnorderedAccess), ResourceStateBits::kUnorderedAccess);
    EXPECT_EQ(ToDx12ResourceState(ResourceState::ShaderResource), ResourceStateBits::kAllShaderResource);
    EXPECT_EQ(ToDx12ResourceState(ResourceState::CopyDest), ResourceStateBits::kCopyDest);
    EXPECT_EQ(ToDx12ResourceState(ResourceState::CopySource), ResourceStateBits::kCopySource);
    EXPECT_EQ(ToDx12ResourceState(ResourceState::IndirectArgs), ResourceStateBits::kIndirectArgument);

    const EnhancedBarrierState rt = ToDx12EnhancedBarrierState(ResourceState::RenderTarget);
    EXPECT_EQ(rt.Sync, BarrierSyncBits::kRenderTarget);
    EXPECT_EQ(rt.Access, BarrierAccessBits::kRenderTarget);
    EXPECT_EQ(rt.Layout, BarrierLayoutId::RenderTarget);

    const EnhancedBarrierState uav = ToDx12EnhancedBarrierState(ResourceState::UnorderedAccess);
    EXPECT_NE((uav.Sync & BarrierSyncBits::kComputeShading), 0u);
    EXPECT_EQ(uav.Access, BarrierAccessBits::kUnorderedAccess);
    EXPECT_EQ(uav.Layout, BarrierLayoutId::UnorderedAccess);

    EXPECT_EQ(ToDx12BlendFactor(BlendFactor::SrcAlpha), BlendId::SrcAlpha);
    EXPECT_EQ(ToDx12BlendFactor(BlendFactor::OneMinusSrcAlpha), BlendId::InvSrcAlpha);
    EXPECT_EQ(ToDx12BlendOp(BlendOp::ReverseSubtract), BlendOpId::RevSubtract);
    EXPECT_EQ(ToDx12ComparisonFunc(CompareOp::GreaterOrEqual), ComparisonFuncId::GreaterEqual);
    EXPECT_EQ(ToDx12CullMode(CullModeFlagBits::Front), CullModeId::Front);
    EXPECT_EQ(ToDx12CullMode(CullModeFlagBits::Back), CullModeId::Back);
    EXPECT_EQ(ToDx12FillMode(PolygonMode::Line), FillModeId::Wireframe);
    EXPECT_TRUE(ToDx12FrontCounterClockwise(FrontFace::CounterClockwise));
    EXPECT_FALSE(ToDx12FrontCounterClockwise(FrontFace::Clockwise));
    EXPECT_EQ(ToDx12PrimitiveTopology(PrimitiveTopology::TriangleStrip), PrimitiveTopologyId::TriangleStrip);
    EXPECT_EQ(ToDx12PrimitiveTopologyType(PrimitiveTopology::LineList), PrimitiveTopologyTypeId::Line);
    EXPECT_EQ(ToDx12ShaderVisibility(kShaderStageVertex), ShaderVisibilityId::Vertex);
    EXPECT_EQ(ToDx12ShaderVisibility(kShaderStageVertex | kShaderStageFragment), ShaderVisibilityId::All);
}

TEST(DX12MappingsTests, RootSignaturePlannerSplitsCombinedAndRejectsOverflow)
{
    DescriptorSetLayoutDesc set0{};
    set0.bindings.push_back({0u, DescriptorType::UniformBuffer, 1u, kShaderStageVertex | kShaderStageFragment});
    set0.bindings.push_back({1u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment});
    set0.bindings.push_back({2u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute, nullptr,
                             kDescriptorBindingReadOnlyStorage});

    const std::array<DescriptorSetLayoutDesc, 1> layouts{set0};
    const RootSignaturePlan validPlan = BuildRootSignaturePlan(layouts, 16u, kShaderStageVertex);
    ASSERT_TRUE(validPlan.Valid) << validPlan.ErrorMessage;
    EXPECT_EQ(validPlan.RootConstantParamIndex, 0u);
    EXPECT_EQ(validPlan.RootConstantCount32Bit, 4u);
    // 4 DWORDs root constants + 1 DWORD resource table + 1 DWORD sampler table = 6 DWORDs.
    EXPECT_EQ(validPlan.TotalDwords, 6u);
    ASSERT_EQ(validPlan.Parameters.size(), 3u);
    EXPECT_FALSE(validPlan.Parameters[1].IsSamplerTable);
    EXPECT_EQ(validPlan.Parameters[1].TotalDescriptors, 3u);
    EXPECT_EQ(validPlan.Parameters[1].Ranges[2].RangeType, DescriptorRangeTypeId::Srv);
    EXPECT_TRUE(validPlan.Parameters[2].IsSamplerTable);
    EXPECT_EQ(validPlan.Parameters[2].Ranges[0].RangeType, DescriptorRangeTypeId::Sampler);

    // 256 bytes = 64 DWORDs push constants leaves zero budget for descriptor tables.
    const RootSignaturePlan overflowPlan = BuildRootSignaturePlan(layouts, 256u, kShaderStageCompute);
    EXPECT_FALSE(overflowPlan.Valid);
    EXPECT_FALSE(overflowPlan.ErrorMessage.empty());

    // Over 64 DWORDs purely from push constants must fail immediately.
    const RootSignaturePlan hugePush = BuildRootSignaturePlan({}, 260u, kShaderStageCompute);
    EXPECT_FALSE(hugePush.Valid);

    // Exact 64-DWORD boundary succeeds when no descriptor tables are added.
    const RootSignaturePlan exactBudget = BuildRootSignaturePlan({}, 256u, kShaderStageCompute);
    EXPECT_TRUE(exactBudget.Valid);
    EXPECT_EQ(exactBudget.TotalDwords, kMaxRootSignatureDwords);
}

TEST(DX12DescriptorHeapTests, PersistentFreeListCoalescingAndLeakTracking)
{
    DescriptorHeapConfig cfg{};
    cfg.Kind = DescriptorHeapKind::CbvSrvUav;
    cfg.PersistentCapacity = 8u;
    cfg.TransientPerFrameCapacity = 0u;
    cfg.FramesInFlight = 1u;
    cfg.DescriptorSizeBytes = 32u;
    cfg.CpuBaseHandle = 0x1000u;
    cfg.GpuBaseHandle = 0x2000u;
    cfg.ShaderVisible = true;

    DescriptorHeapAllocator alloc;
    ASSERT_TRUE(alloc.Initialize(cfg));
    EXPECT_FALSE(alloc.HasLeaks());

    DescriptorAllocation a{};
    DescriptorAllocation b{};
    DescriptorAllocation c{};
    ASSERT_TRUE(alloc.AllocatePersistent(3u, a));
    ASSERT_TRUE(alloc.AllocatePersistent(3u, b));
    ASSERT_TRUE(alloc.AllocatePersistent(2u, c));
    EXPECT_EQ(a.Index, 0u);
    EXPECT_EQ(b.Index, 3u);
    EXPECT_EQ(c.Index, 6u);
    EXPECT_EQ(b.CpuHandle, 0x1000u + 3u * 32u);
    EXPECT_EQ(b.GpuHandle, 0x2000u + 3u * 32u);
    EXPECT_TRUE(alloc.HasLeaks());

    // Exhausted heap refuses allocation cleanly.
    DescriptorAllocation overflow{};
    EXPECT_FALSE(alloc.AllocatePersistent(1u, overflow));

    // Freeing adjacent blocks coalesces so a 6-descriptor request succeeds.
    alloc.FreePersistent(a);
    alloc.FreePersistent(b);
    DescriptorAllocation merged{};
    ASSERT_TRUE(alloc.AllocatePersistent(6u, merged));
    EXPECT_EQ(merged.Index, 0u);

    alloc.FreePersistent(merged);
    alloc.FreePersistent(c);
    EXPECT_FALSE(alloc.HasLeaks());
    const DescriptorHeapStats stats = alloc.GetStats();
    EXPECT_EQ(stats.PersistentLiveCount, 0u);
    EXPECT_EQ(stats.PersistentFreeSlots, 8u);
    EXPECT_EQ(stats.PersistentPeakCount, 8u);
    EXPECT_EQ(stats.FailedAllocations, 1u);
}

TEST(DX12DescriptorHeapTests, TransientRingAlignmentWrapAndExhaustion)
{
    DescriptorHeapConfig cfg{};
    cfg.Kind = DescriptorHeapKind::Sampler;
    cfg.PersistentCapacity = 2u;
    cfg.TransientPerFrameCapacity = 8u;
    cfg.FramesInFlight = 2u;
    cfg.DescriptorSizeBytes = 16u;
    cfg.CpuBaseHandle = 0x5000u;
    cfg.ShaderVisible = false;

    DescriptorHeapAllocator alloc;
    ASSERT_TRUE(alloc.Initialize(cfg));

    alloc.BeginFrame(0u);
    DescriptorAllocation t0{};
    DescriptorAllocation t1{};
    ASSERT_TRUE(alloc.AllocateTransient(1u, t0));
    ASSERT_TRUE(alloc.AllocateTransient(2u, t1, 4u));
    EXPECT_EQ(t0.Index, 2u);
    EXPECT_EQ(t0.GpuHandle, 0u); // CPU-only heap never exposes a GPU handle.
    EXPECT_EQ(t1.Index, 4u);     // Aligned up to next multiple of 4.
    EXPECT_EQ(t1.CpuHandle, 0x5000u + 4u * 16u);

    DescriptorAllocation tooBig{};
    EXPECT_FALSE(alloc.AllocateTransient(5u, tooBig));

    alloc.BeginFrame(1u);
    DescriptorAllocation f1{};
    ASSERT_TRUE(alloc.AllocateTransient(8u, f1));
    EXPECT_EQ(f1.Index, 10u);

    alloc.BeginFrame(0u); // Wraps back to frame slot 0 and resets cursor.
    DescriptorAllocation wrapped{};
    ASSERT_TRUE(alloc.AllocateTransient(8u, wrapped));
    EXPECT_EQ(wrapped.Index, 2u);
    EXPECT_EQ(alloc.GetStats().TransientWrapCount, 1u);
}

TEST(DX12DxilContractTests, ParsesValidContainerAndRejectsMalformedBlobs)
{
    const std::vector<uint8_t> validBlob = BuildSyntheticDxilContainer(DxilShaderStage::Pixel, 6u, 6u, true);
    const DxilContainerMetadata meta = ValidateDxilContainer(validBlob);
    ASSERT_TRUE(meta.Valid) << meta.ErrorMessage;
    EXPECT_TRUE(meta.HasDxilChunk);
    EXPECT_TRUE(meta.HasReflectionChunk);
    EXPECT_EQ(meta.Stage, DxilShaderStage::Pixel);
    EXPECT_EQ(meta.ShaderModelMajor, 6u);
    EXPECT_EQ(meta.ShaderModelMinor, 6u);
    EXPECT_EQ(meta.BitcodeSizeBytes, 16u);
    EXPECT_EQ(meta.Digest[0], 1u);
    EXPECT_EQ(BuildDxilTargetProfile(meta.Stage, meta.ShaderModelMajor, meta.ShaderModelMinor), "ps_6_6");
    EXPECT_EQ(BuildDxilTargetProfile(DxilShaderStage::Mesh, 6u, 6u), "ms_6_6");

    // Truncated header.
    const std::vector<uint8_t> truncated(validBlob.begin(), validBlob.begin() + 12);
    EXPECT_FALSE(ValidateDxilContainer(truncated).Valid);

    // Bad DXBC magic.
    std::vector<uint8_t> badMagic = validBlob;
    badMagic[0] = 'X';
    EXPECT_FALSE(ValidateDxilContainer(badMagic).Valid);

    // Oversized declared total size.
    std::vector<uint8_t> oversized = validBlob;
    WriteU32LE(oversized, 24u, static_cast<uint32_t>(validBlob.size() + 64u));
    EXPECT_FALSE(ValidateDxilContainer(oversized).Valid);

    // Missing DXIL FourCC chunk.
    const std::vector<uint8_t> missingDxil = BuildSyntheticDxilContainer(
        DxilShaderStage::Compute, 6u, 5u, false, MakeDxilFourCC('S', 'F', 'I', '0'));
    EXPECT_FALSE(ValidateDxilContainer(missingDxil).Valid);

    // Bad DXIL program magic inside DXIL chunk.
    const std::vector<uint8_t> badProgramMagic = BuildSyntheticDxilContainer(
        DxilShaderStage::Compute, 6u, 5u, false, kDxilChunkFourCC, MakeDxilFourCC('N', 'O', 'P', 'E'));
    EXPECT_FALSE(ValidateDxilContainer(badProgramMagic).Valid);
}

TEST(DX12DeviceFactoryTests, SupportFlagMatchesPlatformBuildAndHandlesEnvOverride)
{
#if defined(_WIN32) && defined(GE_RENDERING_DX12)
    constexpr bool kExpectDx12 = true;
#else
    constexpr bool kExpectDx12 = false;
#endif
    EXPECT_EQ(DeviceFactory::IsAPISupported(GraphicsAPI::DX12), kExpectDx12);

    DeviceDesc desc{};
    desc.preferredAPI = GraphicsAPI::DX12;
    {
        ScopedEnvVar env("GE_GFX_API", "dx12");
        if (!kExpectDx12)
        {
            EXPECT_EQ(DeviceFactory::CreateDevice(desc), nullptr);
        }
        else
        {
            EXPECT_NE(DeviceFactory::CreateDevice(desc), nullptr);
        }
    }
    {
        ScopedEnvVar env("GE_GFX_API", "d3d12");
        if (!kExpectDx12)
        {
            EXPECT_EQ(DeviceFactory::CreateDevice(desc), nullptr);
        }
    }
}

namespace
{
// Minimal valid SPIR-V 1.3 compute shader with LocalSize(8, 4, 1) and a uniform buffer at set=0, binding=0.
std::vector<uint8_t> BuildMinimalComputeSpirv(uint32_t localSizeX = 8u, uint32_t localSizeY = 4u)
{
    // IDs:
    // 1: main (fn), 2: void, 3: fn()->void, 4: label, 5: u32, 6: struct{u32}, 7: ptr Uniform struct, 8: var ubo
    std::vector<uint32_t> w;
    auto op = [&w](uint16_t opcode, std::initializer_list<uint32_t> operands)
    {
        const uint32_t wordCount = static_cast<uint32_t>(1u + operands.size());
        w.push_back((wordCount << 16u) | opcode);
        for (uint32_t operand : operands)
        {
            w.push_back(operand);
        }
    };

    // Header: Magic, Version 1.3, Generator, Bound, Schema.
    w.push_back(0x07230203u);
    w.push_back(0x00010300u);
    w.push_back(0u);
    w.push_back(9u);
    w.push_back(0u);

    op(17u, {1u});                                 // OpCapability Shader
    op(14u, {0u, 1u});                             // OpMemoryModel Logical GLSL450
    op(15u, {5u, 1u, 0x6E69616Du, 0u, 8u});        // OpEntryPoint GLCompute %1 "main" %8
    op(16u, {1u, 17u, localSizeX, localSizeY, 1u}); // OpExecutionMode LocalSize
    op(71u, {6u, 2u});                             // OpDecorate %6 Block
    op(72u, {6u, 0u, 35u, 0u});                    // OpMemberDecorate %6 0 Offset 0
    op(71u, {8u, 34u, 0u});                        // OpDecorate %8 DescriptorSet 0
    op(71u, {8u, 33u, 0u});                        // OpDecorate %8 Binding 0
    op(19u, {2u});                                 // OpTypeVoid
    op(33u, {3u, 2u});                             // OpTypeFunction %3 %2
    op(21u, {5u, 32u, 0u});                        // OpTypeInt 32 0
    op(30u, {6u, 5u});                             // OpTypeStruct %5
    op(32u, {7u, 2u, 6u});                         // OpTypePointer Uniform %6
    op(59u, {7u, 8u, 2u});                         // OpVariable %7 %8 Uniform
    op(54u, {2u, 1u, 0u, 3u});                     // OpFunction
    op(248u, {4u});                                // OpLabel
    op(253u, {});                                  // OpReturn
    op(56u, {});                                   // OpFunctionEnd

    std::vector<uint8_t> bytes(w.size() * sizeof(uint32_t));
    std::memcpy(bytes.data(), w.data(), bytes.size());
    return bytes;
}
} // namespace

TEST(DX12ShaderTranslatorTests, TranslatesSpirvToHlslSm66WithDeterministicCache)
{
    ClearDx12ShaderTranslationCache();
    const std::vector<uint8_t> spirv = BuildMinimalComputeSpirv(8u, 4u);
    ASSERT_TRUE(IsSpirvBlob(spirv));
    EXPECT_FALSE(IsSpirvBlob(BuildSyntheticDxilContainer(DxilShaderStage::Compute, 6u, 6u)));

    DescriptorSetLayoutDesc set0{};
    set0.bindings.push_back({0u, DescriptorType::UniformBuffer, 1u, kShaderStageCompute});

    Dx12ShaderTranslationOptions opts{};
    opts.Stage = Dx12ShaderStage::Compute;
    opts.EntryPoint = "main";
    opts.SetLayouts.push_back(set0);
    opts.PushConstantSizeBytes = 16u;

    const uint64_t hashA = ComputeDx12TranslationHash(spirv, opts);
    const uint64_t hashB = ComputeDx12TranslationHash(spirv, opts);
    EXPECT_EQ(hashA, hashB);

    Dx12ShaderTranslationOptions changedOpts = opts;
    changedOpts.ShaderModelMinor = 7u;
    EXPECT_NE(hashA, ComputeDx12TranslationHash(spirv, changedOpts));

    // Oversized push constants fail immediately even without a compiler.
    Dx12ShaderTranslationOptions hugePush = opts;
    hugePush.PushConstantSizeBytes = 300u;
    EXPECT_FALSE(TranslateSpirvToHlslSm66(spirv, hugePush).Success);

    if (!IsSpirvToHlslTranslatorAvailable())
    {
        GTEST_SKIP() << "SPIRV-Cross HLSL is not linked in this build configuration";
    }

    const Dx12ShaderTranslationResult first = TranslateSpirvToHlslSm66(spirv, opts);
    ASSERT_TRUE(first.Success) << first.Error;
    EXPECT_FALSE(first.CacheHit);
    EXPECT_EQ(first.TargetProfile, "cs_6_6");
    EXPECT_EQ(first.LocalSizeX, 8u);
    EXPECT_EQ(first.LocalSizeY, 4u);
    EXPECT_EQ(first.LocalSizeZ, 1u);
    EXPECT_NE(first.Hlsl.find("numthreads(8, 4, 1)"), std::string::npos);

    const Dx12ShaderTranslationResult second = TranslateSpirvToHlslSm66(spirv, opts);
    ASSERT_TRUE(second.Success) << second.Error;
    EXPECT_TRUE(second.CacheHit);
    EXPECT_EQ(second.Hlsl, first.Hlsl);

    // Injectable compiler hook produces a validated DXIL container.
    std::vector<uint8_t> dxilOut;
    std::string errOut;
    const std::vector<uint8_t> fakeDxil = BuildSyntheticDxilContainer(DxilShaderStage::Compute, 6u, 6u);
    const DxilCompilerHook hook = [&](std::string_view src, const DxilCompileOptions& compileOpts) -> DxilCompileResult
    {
        EXPECT_FALSE(src.empty());
        EXPECT_EQ(compileOpts.Stage, DxilShaderStage::Compute);
        EXPECT_EQ(compileOpts.ShaderModelMajor, 6u);
        EXPECT_EQ(compileOpts.ShaderModelMinor, 6u);
        return {true, fakeDxil, {}};
    };
    ASSERT_TRUE(TranslateAndCompileSpirvToDxil(spirv, opts, false, dxilOut, errOut, hook)) << errOut;
    EXPECT_TRUE(ValidateDxilContainer(dxilOut).Valid);
}

TEST(DX12BindlessAndMeshTests, UnboundedRootSignatureAndGenerationalBindlessPool)
{
    DescriptorSetLayoutDesc bindlessSet{};
    bindlessSet.bindings.push_back({0u, DescriptorType::Texture, kUnboundedDescriptorCount, kShaderStageFragment});

    const std::array<DescriptorSetLayoutDesc, 1> layouts{bindlessSet};
    const RootSignaturePlan plan = BuildRootSignaturePlan(
        layouts, 16u, kShaderStageVertex | kShaderStageFragment, false, 99u, true);
    ASSERT_TRUE(plan.Valid) << plan.ErrorMessage;
    EXPECT_TRUE(plan.EnableDirectHeapIndexing);
    EXPECT_NE(plan.Flags & RootSignatureFlagBits::kCbvSrvUavHeapDirectlyIndexed, 0u);
    EXPECT_NE(plan.Flags & RootSignatureFlagBits::kSamplerHeapDirectlyIndexed, 0u);
    ASSERT_EQ(plan.Parameters.size(), 2u);
    EXPECT_TRUE(plan.Parameters[1].HasUnboundedRange);
    EXPECT_TRUE(plan.Parameters[1].Ranges[0].IsUnbounded);

    // Reject trailing bindings after an unbounded range in the same table.
    DescriptorSetLayoutDesc invalidSet = bindlessSet;
    invalidSet.bindings.push_back({1u, DescriptorType::Texture, 1u, kShaderStageFragment});
    const std::array<DescriptorSetLayoutDesc, 1> badLayouts{invalidSet};
    EXPECT_FALSE(BuildRootSignaturePlan(badLayouts, 0u, kShaderStageFragment).Valid);

    // Generational bindless slot pool defers reuse until fence completes and bumps generation.
    BindlessSlotPool pool;
    ASSERT_TRUE(pool.Initialize(4u));
    uint32_t s0 = 0u, g0 = 0u, s1 = 0u, g1 = 0u;
    ASSERT_TRUE(pool.Allocate(s0, g0));
    ASSERT_TRUE(pool.Allocate(s1, g1));
    EXPECT_TRUE(pool.IsLive(s0, g0));
    ASSERT_TRUE(pool.Retire(s0, g0, 10u));
    EXPECT_FALSE(pool.IsLive(s0, g0));
    EXPECT_EQ(pool.ReclaimCompleted(9u), 0u);
    EXPECT_EQ(pool.ReclaimCompleted(10u), 1u);

    uint32_t s2 = 0u, g2 = 0u;
    ASSERT_TRUE(pool.Allocate(s2, g2));
    EXPECT_EQ(s2, s0);
    EXPECT_NE(g2, g0);
    EXPECT_FALSE(pool.IsLive(s0, g0));
    EXPECT_TRUE(pool.IsLive(s2, g2));

    // Mesh indirect signature and stream plan validation.
    const IndirectSignatureSpec meshSpec = GetIndirectSignatureSpec(IndirectSignatureKind::DispatchMesh);
    EXPECT_EQ(meshSpec.StrideBytes, 12u);
    EXPECT_TRUE(ValidateMeshPipelineStream(true, true, true, 1u, true, 1u).Valid);
    EXPECT_FALSE(ValidateMeshPipelineStream(true, false, true, 1u, true, 1u).Valid);
    EXPECT_FALSE(ValidateMeshPipelineStream(false, true, false, 0u, false, 1u).Valid);
    EXPECT_FALSE(ValidateMeshPipelineStream(false, true, true, 9u, false, 1u).Valid);
}

TEST(DX12ParityContractsTests, RayTracingSbtHdrAndUpscalerFallback)
{
    // DXR 1.1 SBT alignment and TLAS instance contract.
    EXPECT_EQ(sizeof(TlasInstanceData), 64u);
    RayTracingPipelineCapabilities rtCaps{};
    rtCaps.SupportsRayQuery = true;
    rtCaps.SupportsRayTracingPipeline = true;
    rtCaps.ShaderGroupHandleSize = 32u;
    rtCaps.ShaderGroupHandleAlignment = 32u;
    rtCaps.ShaderGroupBaseAlignment = 64u;
    rtCaps.MaxRayRecursionDepth = 31u;

    ShaderBindingTableLayout sbt{};
    ShaderBindingTableCounts counts{1u, 1u, 2u, 0u, 0u};
    std::string err;
    ASSERT_TRUE(ComputeShaderBindingTableLayout(rtCaps, counts, sbt, &err)) << err;
    EXPECT_EQ(sbt.RayGen.Offset % 64u, 0u);
    EXPECT_EQ(sbt.Miss.Offset % 64u, 0u);
    EXPECT_EQ(sbt.HitGroup.Offset % 64u, 0u);

    // HDR10 / scRGB negotiation plan.
    const HdrNegotiationPlan pq = PlanDx12HdrSwapchain(
        HdrOutputMode::HDR10_PQ, HdrSwapchainBitDepth::Bit10, true, false);
    ASSERT_TRUE(pq.Valid);
    EXPECT_EQ(pq.Format, DxgiFormatId::R10G10B10A2Unorm);
    EXPECT_EQ(pq.ColorSpace, DxgiColorSpaceId::RgbFullG2084NoneP2020);
    EXPECT_EQ(pq.ResolvedMode, HdrOutputMode::HDR10_PQ);

    const HdrNegotiationPlan scrgb = PlanDx12HdrSwapchain(
        HdrOutputMode::ScRGB, HdrSwapchainBitDepth::Float16, true, true);
    ASSERT_TRUE(scrgb.Valid);
    EXPECT_EQ(scrgb.Format, DxgiFormatId::R16G16B16A16Float);
    EXPECT_EQ(scrgb.ColorSpace, DxgiColorSpaceId::RgbFullG10NoneP709);
    EXPECT_EQ(scrgb.ResolvedMode, HdrOutputMode::ScRGB);

    EXPECT_FALSE(PlanDx12HdrSwapchain(HdrOutputMode::HDR10_PQ, HdrSwapchainBitDepth::Bit10, false, false).Valid);

    // Upscaling hooks honestly fall back to BuiltInTaa / None when external DLLs are absent.
    UpscalingProviderRegistry registry;
    Dx12ExternalUpscalerRuntimeStatus absent{};
    RegisterDx12UpscalingProviders(registry, absent);
    EXPECT_EQ(registry.ResolveTemporalUpscalerBackend(TemporalUpscalerBackend::Fsr),
              TemporalUpscalerBackend::BuiltInTaa);
    EXPECT_EQ(registry.ResolveFrameGenerationBackend(FrameGenerationBackend::FsrFrameGen),
              FrameGenerationBackend::None);

    Dx12ExternalUpscalerRuntimeStatus present{};
    present.FsrLibraryPresent = true;
    present.FsrFrameGenLibraryPresent = true;
    RegisterDx12UpscalingProviders(registry, present);
    EXPECT_EQ(registry.ResolveTemporalUpscalerBackend(TemporalUpscalerBackend::Fsr),
              TemporalUpscalerBackend::Fsr);
    EXPECT_EQ(registry.ResolveFrameGenerationBackend(FrameGenerationBackend::FsrFrameGen),
              FrameGenerationBackend::FsrFrameGen);
}

TEST(DX12MappingsTests, ShadingRateSubresourceBarriersAndIndirectStride)
{
    EXPECT_EQ(ToDx12ShadingRate(ShadingRate::Rate1x1), ShadingRateId::Rate1x1);
    EXPECT_EQ(ToDx12ShadingRate(ShadingRate::Rate1x2), ShadingRateId::Rate1x2);
    EXPECT_EQ(ToDx12ShadingRate(ShadingRate::Rate2x1), ShadingRateId::Rate2x1);
    EXPECT_EQ(ToDx12ShadingRate(ShadingRate::Rate2x2), ShadingRateId::Rate2x2);
    EXPECT_EQ(ToDx12ShadingRate(ShadingRate::Rate2x4), ShadingRateId::Rate2x4);
    EXPECT_EQ(ToDx12ShadingRate(ShadingRate::Rate4x2), ShadingRateId::Rate4x2);
    EXPECT_EQ(ToDx12ShadingRate(ShadingRate::Rate4x4), ShadingRateId::Rate4x4);

    EXPECT_EQ(ToDx12ShadingRateCombiner(ShadingRateCombiner::Keep), ShadingRateCombinerId::Passthrough);
    EXPECT_EQ(ToDx12ShadingRateCombiner(ShadingRateCombiner::Replace), ShadingRateCombinerId::Override);
    EXPECT_EQ(ToDx12ShadingRateCombiner(ShadingRateCombiner::Min), ShadingRateCombinerId::Min);
    EXPECT_EQ(ToDx12ShadingRateCombiner(ShadingRateCombiner::Max), ShadingRateCombinerId::Max);
    EXPECT_EQ(ToDx12ShadingRateCombiner(ShadingRateCombiner::Mul), ShadingRateCombinerId::Sum);

    // Full-resource barrier returns D3D12_BARRIER_SUBRESOURCE_ALL sentinel.
    const TextureBarrierSubresourcePlan allPlan = PlanTextureBarrierSubresources(0u, 4u, 0u, 2u, 4u, 2u);
    EXPECT_TRUE(allPlan.IsAllSubresources);
    EXPECT_EQ(allPlan.IndexOrFirstMipLevel, 0xFFFFFFFFu);

    // Single subresource computes linear subresource index (mip + layer * mipCount).
    const TextureBarrierSubresourcePlan singlePlan = PlanTextureBarrierSubresources(2u, 1u, 1u, 1u, 4u, 3u);
    EXPECT_FALSE(singlePlan.IsAllSubresources);
    EXPECT_EQ(singlePlan.IndexOrFirstMipLevel, 6u);
    EXPECT_EQ(singlePlan.NumMipLevels, 0u);

    // Partial multi-mip/layer range preserves explicit bounds.
    const TextureBarrierSubresourcePlan rangePlan = PlanTextureBarrierSubresources(1u, 2u, 1u, 2u, 4u, 4u);
    EXPECT_FALSE(rangePlan.IsAllSubresources);
    EXPECT_EQ(rangePlan.IndexOrFirstMipLevel, 1u);
    EXPECT_EQ(rangePlan.NumMipLevels, 2u);
    EXPECT_EQ(rangePlan.FirstArraySlice, 1u);
    EXPECT_EQ(rangePlan.NumArraySlices, 2u);
    EXPECT_EQ(rangePlan.NumPlanes, 1u);

    // Indirect stride never shrinks below the ABI minimum for the command kind.
    EXPECT_EQ(ResolveIndirectCommandStride(IndirectSignatureKind::Draw, 0u), 16u);
    EXPECT_EQ(ResolveIndirectCommandStride(IndirectSignatureKind::DrawIndexed, 12u), 20u);
    EXPECT_EQ(ResolveIndirectCommandStride(IndirectSignatureKind::DrawIndexed, 32u), 32u);
    EXPECT_EQ(ResolveIndirectCommandStride(IndirectSignatureKind::DispatchMesh, 16u), 16u);
}

TEST(DX12ShaderTranslatorTests, DxcArgumentsOmitEntryForLibrariesAndTrackCacheStats)
{
    DxilCompileOptions libOpts{};
    libOpts.Stage = DxilShaderStage::Library;
    libOpts.ShaderModelMajor = 6u;
    libOpts.ShaderModelMinor = 6u;
    libOpts.EntryPoint = "ShouldBeOmitted";
    libOpts.WarningsAsErrors = true;
    libOpts.Defines = {"FOO=1"};
    libOpts.IncludeDirs = {"Shaders/Includes"};
    const std::vector<std::string> libArgs = BuildDxcCompileArguments(libOpts);

    auto hasArg = [](const std::vector<std::string>& args, std::string_view token)
    {
        for (const std::string& a : args)
        {
            if (a == token)
            {
                return true;
            }
        }
        return false;
    };
    EXPECT_FALSE(hasArg(libArgs, "-E"));
    EXPECT_TRUE(hasArg(libArgs, "lib_6_6"));
    EXPECT_TRUE(hasArg(libArgs, "-HV"));
    EXPECT_TRUE(hasArg(libArgs, "2021"));
    EXPECT_TRUE(hasArg(libArgs, "-WX"));
    EXPECT_TRUE(hasArg(libArgs, "-O3"));
    EXPECT_TRUE(hasArg(libArgs, "FOO=1"));
    EXPECT_TRUE(hasArg(libArgs, "Shaders/Includes"));

    DxilCompileOptions vsOpts{};
    vsOpts.Stage = DxilShaderStage::Vertex;
    vsOpts.EntryPoint = "VSMain";
    vsOpts.EnableDebugInfo = true;
    vsOpts.PackMatrixRowMajor = true;
    const std::vector<std::string> vsArgs = BuildDxcCompileArguments(vsOpts);
    EXPECT_TRUE(hasArg(vsArgs, "-E"));
    EXPECT_TRUE(hasArg(vsArgs, "VSMain"));
    EXPECT_TRUE(hasArg(vsArgs, "vs_6_6"));
    EXPECT_TRUE(hasArg(vsArgs, "-Zi"));
    EXPECT_TRUE(hasArg(vsArgs, "-Od"));
    EXPECT_TRUE(hasArg(vsArgs, "-Zpr"));

    // Cache stats reset cleanly and DXIL keys distinguish debug vs release.
    ClearDx12ShaderTranslationCache();
    const Dx12ShaderCacheStats emptyStats = GetDx12ShaderCacheStats();
    EXPECT_EQ(emptyStats.HlslEntries, 0u);
    EXPECT_EQ(emptyStats.DxilEntries, 0u);
    EXPECT_EQ(emptyStats.HlslHits, 0u);
    EXPECT_EQ(emptyStats.DxilHits, 0u);
    EXPECT_NE(ComputeDx12DxilCacheKey(0x1234ull, false), ComputeDx12DxilCacheKey(0x1234ull, true));

    // Embedded HLSL helper rejects empty source and validates hook output.
    std::vector<uint8_t> outDxil;
    std::string err;
    EXPECT_FALSE(CompileEmbeddedHlslToDxil("", DxilShaderStage::Compute, "main", outDxil, err));
    const std::vector<uint8_t> synthetic = BuildSyntheticDxilContainer(DxilShaderStage::Compute, 6u, 6u);
    const DxilCompilerHook hook = [&](std::string_view, const DxilCompileOptions& opts) -> DxilCompileResult
    {
        EXPECT_EQ(opts.Stage, DxilShaderStage::Compute);
        return {true, synthetic, {}};
    };
    ASSERT_TRUE(CompileEmbeddedHlslToDxil("[numthreads(1,1,1)] void main(){}", DxilShaderStage::Compute,
                                          "main", outDxil, err, hook)) << err;
    EXPECT_TRUE(ValidateDxilContainer(outDxil).Valid);
}

TEST(DX12QueryPoolTests, SliceLayoutAndTimestampConversionMath)
{
    IQueryPool::Config cfg{};
    cfg.MaxTimestampQueries = 128u;
    cfg.MaxOcclusionQueries = 64u;
    cfg.MaxPipelineStatsQueries = 32u;
    cfg.FramesInFlight = 3u;

    const QueryPoolSliceLayout layout = ComputeQueryPoolSliceLayout(cfg);
    EXPECT_EQ(layout.TotalTimestampSlots, 384u);
    EXPECT_EQ(layout.TotalOcclusionSlots, 192u);
    EXPECT_EQ(layout.TotalPipelineStatsSlots, 96u);
    EXPECT_EQ(layout.TimestampOffset(0u), 0u);
    EXPECT_EQ(layout.TimestampOffset(2u), 256u);
    EXPECT_EQ(layout.TimestampOffset(3u), 0u);
    EXPECT_EQ(layout.OcclusionOffset(1u), 64u);
    EXPECT_EQ(layout.PipelineStatsOffset(2u), 64u);
    EXPECT_EQ(layout.TimestampReadbackBytes, 384ull * 8ull);
    EXPECT_EQ(layout.PipelineStatsReadbackBytes, 96ull * 88ull);

    EXPECT_DOUBLE_EQ(ComputeTimestampPeriodNs(0u), 0.0);
    EXPECT_NEAR(ComputeTimestampPeriodNs(1000000000ull), 1.0, 1e-6);
    EXPECT_NEAR(TimestampTicksToMs(1000000ull, 1000000000ull), 1.0, 1e-6);
    EXPECT_DOUBLE_EQ(TimestampTicksToMs(100ull, 0u), 0.0);

    uint64_t ticks = 0u;
    EXPECT_TRUE(ComputeTimestampSpanTicks(100u, 350u, ticks));
    EXPECT_EQ(ticks, 250u);
    EXPECT_FALSE(ComputeTimestampSpanTicks(400u, 100u, ticks));
    EXPECT_EQ(ticks, 0u);
}

#if defined(_WIN32) && defined(GE_RENDERING_DX12)
TEST(DX12LiveDeviceTests, BufferStagingQueryPoolViewsAndMemoryResidency)
{
    DeviceDesc desc{};
    desc.preferredAPI = GraphicsAPI::DX12;
    desc.enableValidation = false;
    std::unique_ptr<IDevice> device = DeviceFactory::CreateDevice(desc);
    ASSERT_NE(device, nullptr);
    EXPECT_EQ(device->GetAPI(), GraphicsAPI::DX12);
    EXPECT_TRUE(device->HasDedicatedComputeQueue());
    EXPECT_TRUE(device->GetGpuToolingReport().DebugLabelsAvailable);
    EXPECT_NE(device->GetQueryPool(), nullptr);
    EXPECT_TRUE(device->GetQueryPool()->IsValid());
    EXPECT_TRUE(device->GetQueryPool()->SupportsPipelineStatistics());

    BufferDesc gpuDesc{};
    gpuDesc.size = 64u;
    gpuDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferSrc | BufferUsage::TransferDst);
    gpuDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
    BufferHandle gpuBuf = device->CreateBuffer(gpuDesc);
    ASSERT_TRUE(gpuBuf.IsValid());

    const std::array<uint32_t, 4> pattern = {0x11223344u, 0x55667788u, 0x99AABBCCu, 0xDDEEFF00u};
    device->UpdateBuffer(gpuBuf, 0u, sizeof(pattern), pattern.data());

    // All-or-nothing UpdateBufferRanges ignores batches containing an out-of-bounds write.
    const uint32_t sentinel = 0xCAFEBABEu;
    const std::array<BufferUpdateRange, 2> badBatch = {{
        {0u, sizeof(sentinel), &sentinel},
        {60u, 16u, &sentinel},
    }};
    device->UpdateBufferRanges(gpuBuf, badBatch);

    BufferDesc rbDesc{};
    rbDesc.size = sizeof(pattern);
    rbDesc.usage = static_cast<uint32_t>(BufferUsage::TransferDst);
    rbDesc.memoryUsage = BufferMemoryUsage::Readback;
    BufferHandle rbBuf = device->CreateBuffer(rbDesc);
    ASSERT_TRUE(rbBuf.IsValid());

    ASSERT_TRUE(device->BeginFrame());
    std::unique_ptr<CommandList> cmd = device->CreateCommandList(IDevice::QueueType::Graphics);
    cmd->Begin();
    const uint32_t tsBegin = device->GetQueryPool()->WriteTimestamp(cmd.get(), TimestampPoint::SpanBegin, "begin");
    cmd->CopyBuffer(gpuBuf, rbBuf, sizeof(pattern), 0u, 0u);
    const uint32_t tsEnd = device->GetQueryPool()->WriteTimestamp(cmd.get(), TimestampPoint::SpanEnd, "end");
    cmd->End();
    device->ExecuteCommandLists({cmd.get()});
    device->WaitForIdle();

    const void* mapped = device->MapBuffer(rbBuf);
    ASSERT_NE(mapped, nullptr);
    std::array<uint32_t, 4> readback{};
    std::memcpy(readback.data(), mapped, sizeof(readback));
    device->UnmapBuffer(rbBuf);
    EXPECT_EQ(readback, pattern);

    EXPECT_NE(tsBegin, UINT32_MAX);
    EXPECT_NE(tsEnd, UINT32_MAX);
    EXPECT_TRUE(device->GetBufferMemoryResidency(gpuBuf).reported);
    EXPECT_TRUE(device->GetBufferMemoryResidency(gpuBuf).deviceLocal);
    EXPECT_FALSE(device->GetMemoryResidencyReport().heaps.empty());

    TextureDesc texDesc{};
    texDesc.width = 16u;
    texDesc.height = 16u;
    texDesc.mipLevels = 3u;
    texDesc.format = TextureFormat::RGBA8_UNORM;
    texDesc.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::UnorderedAccess |
                                          TextureUsage::RenderTarget);
    TextureHandle tex = device->CreateTexture(texDesc);
    ASSERT_TRUE(tex.IsValid());
    TextureViewDesc viewDesc{};
    viewDesc.baseMip = 1u;
    viewDesc.levelCount = 1u;
    TextureViewHandle view = device->CreateTextureView(tex, viewDesc);
    ASSERT_TRUE(view.IsValid());

    cmd->Begin();
    cmd->ClearColorImageSubresource(tex, 1u, 0u, ColorLinear(0.25f, 0.5f, 0.75f, 1.0f));
    cmd->End();
    device->ExecuteCommandLists({cmd.get()});
    device->WaitForIdle();

    device->DestroyTextureView(view);
    device->DestroyTexture(tex);
    device->DestroyBuffer(rbBuf);
    device->DestroyBuffer(gpuBuf);
}
#endif
