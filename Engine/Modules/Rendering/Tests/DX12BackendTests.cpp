#include <gtest/gtest.h>

#include "Rendering/Core/Device.h"
#include "Source/DX12/DX12DescriptorHeap.h"
#include "Source/DX12/DX12DxilContract.h"
#include "Source/DX12/DX12Mappings.h"

#include <array>
#include <cstdint>
#include <cstdlib>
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
