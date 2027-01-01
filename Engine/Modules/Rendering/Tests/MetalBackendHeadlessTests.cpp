// Headless Metal backend tests: resources, copies, sync (milestone 2) and the
// SPIRV-Cross pipeline + argument-buffer descriptor path (milestone 3).

#include <gtest/gtest.h>
#include "Logger/Logger.h"

#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Common/Utils.h"
#include "Rendering/Core/AccelerationStructure.h"
#include "Rendering/Core/GPUScene.h"
#include "Rendering/Core/BarrierMapping.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/QueryPool.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGWindowFrame.h"
#include "Rendering/Geometry/VertexLayoutBuilder.h"
#include "Rendering/Materials/MaterialBuilder.h"
#include "Rendering/Materials/Shader/ShaderReflection.h"
#include "Rendering/Utils/TextureUploadHelpers.h"

#include "JobSystem/JobCounter.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Mathematics/HalfFloat.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Memory/AllocationCountScope.h"
#include "Platform/Environment.h"

#include "../Source/Metal/Metal4/Metal4CommandList.h"
#include "../Source/Metal/Metal4/Metal4Context.h"
#include "../Source/Metal/Metal4/Metal4Recording.h"
#include "../Source/Metal/Metal4/Metal4Support.h"
#include "../Source/Metal/Metal4/Metal4TextureViewPool.h"
#include "../Source/Metal/MetalArgumentBufferLayout.h"
#include "../Source/Metal/MetalDirectBindings.h"
#include "../Source/Metal/MetalCommand/MetalCommandList.h"
#include "../Source/Metal/MetalCompletedHandler.h"
#include "../Source/Metal/MetalDevice.h"
#include "../Source/Metal/MetalIndirectCount/MetalIndirectCountResources.h"
#include "../Source/Metal/MetalShaderTranslator.h"
#include "../Source/Metal/MetalSwapchain.h"
#include "LogCapture.h"
#include "MetalTestDevice.h"
#include "PushBlockMslLayout.h"
#include "ScopedEnvVar.h"
#include "StagedTestPaths.h"
#include "TestGlslCompile.h"
#include "TextureLimitCreateChecks.h"

#include <objc/runtime.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <filesystem>
#include <functional>
#include <future>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace GameEngine::Rendering
{
struct MetalCommandListTestAccess
{
    static BufferHandle GetRetainedVertexBuffer(const CommandList& list, uint32_t slot)
    {
        const auto* metal4 = dynamic_cast<const Metal4CommandList*>(&list);
        const auto& buffers =
            metal4 != nullptr ? metal4->m_VertexBuffers : static_cast<const MetalCommandList&>(list).m_VertexBuffers;
        return slot < buffers.size() ? buffers[slot] : BufferHandle{};
    }

    // Metal 3 command path only.
    static MTL::CommandBuffer* GetBuffer(CommandList& list)
    {
        return static_cast<MetalCommandList&>(list).m_CommandBuffer;
    }

    static MTL::CommandBuffer* RetainBuffer(CommandList& list)
    {
        auto* buffer = GetBuffer(list);
        if (buffer)
            buffer->retain();
        return buffer;
    }

    static MTL::Stages PendingBarrierAfter(const Metal4CommandList& list)
    {
        return list.m_PendingBarriers.AllAfterStages();
    }

    static MTL::Stages PendingBarrierBefore(const Metal4CommandList& list)
    {
        return list.m_PendingBarriers.AllBeforeStages();
    }

    static uint32_t CurrentEncoderWaitCount(const Metal4CommandList& list)
    {
        return list.m_EncoderFences.CurrentEncoderWaitCount();
    }

    static uint32_t TotalFenceWaits(const Metal4CommandList& list)
    {
        return list.m_EncoderFences.TotalFenceWaits();
    }

#if GE_DEBUG_INSTRUMENTATION
    static uint64_t IndirectCountDirectDrawCallCount(const CommandList& list)
    {
        const auto* metal4 = dynamic_cast<const Metal4CommandList*>(&list);
        return metal4 != nullptr ? metal4->DebugGetIndirectCountDirectDrawCallCount()
                                 : static_cast<const MetalCommandList&>(list).DebugGetIndirectCountDirectDrawCallCount();
    }

    static uint64_t IndirectCountTranslationCount(const CommandList& list)
    {
        const auto* metal4 = dynamic_cast<const Metal4CommandList*>(&list);
        return metal4 != nullptr ? metal4->DebugGetIndirectCountTranslationCount()
                                 : static_cast<const MetalCommandList&>(list).DebugGetIndirectCountTranslationCount();
    }
#endif
};

struct MetalDeviceTestAccess
{
    static MTL::IOCommandQueue* DirectFileQueue(IDevice& device)
    {
        return static_cast<MetalDevice&>(device).m_IoCommandQueue;
    }

    static void FailSubmission(MetalDevice& device) { device.RecordSubmissionFailure(); }

    static bool UsesMetal4(IDevice& device) { return static_cast<MetalDevice&>(device).UsesMetal4(); }

    static void DisableIndirectCount(MetalDevice& device)
    {
        if (device.m_IndirectCountResources)
        {
            device.m_IndirectCountResources->Shutdown();
            device.m_IndirectCountResources.reset();
        }
        device.m_Capabilities.supportsDrawIndirectCountNative = false;
    }

    static NS::SharedPtr<MTL::SharedEvent> GetSemaphore(MetalDevice& device, SemaphoreHandle handle)
    {
        std::lock_guard lock(device.m_ResourceMutex);
        return NS::RetainPtr(device.m_Semaphores.Get(ToGeneric(handle))->event);
    }

    static bool AllBuffersRetired(MetalDevice& device)
    {
        for (const auto& count : device.m_SlotInFlightCbs)
            if (count.load() != 0)
                return false;
        return device.m_GraphicsCbsInFlight.load() == 0;
    }

    // The frames the GPU may still run when the next frame starts: the frame permits the device holds.
    static constexpr uint32_t FramesQueuedOnGpu() { return MetalDevice::kFramesQueuedOnGpu; }

    // `freed` turns true when libdispatch frees the device's frame-pacing semaphore.
    static void ObserveFrameSemaphoreRelease(MetalDevice& device, std::atomic<bool>* freed)
    {
        dispatch_set_context(device.m_FrameSemaphore, freed);
        dispatch_set_finalizer_f(device.m_FrameSemaphore,
                                 [](void* context) { static_cast<std::atomic<bool>*>(context)->store(true); });
    }

    static uint32_t FramePermits(MetalDevice& device)
    {
        uint32_t count = 0;
        while (dispatch_semaphore_wait(device.m_FrameSemaphore, DISPATCH_TIME_NOW) == 0)
            ++count;
        for (uint32_t i = 0; i < count; ++i)
            dispatch_semaphore_signal(device.m_FrameSemaphore);
        return count;
    }

    static bool TryAcquireFramePermit(MetalDevice& device)
    {
        return dispatch_semaphore_wait(device.m_FrameSemaphore, DISPATCH_TIME_NOW) == 0;
    }

    static std::shared_ptr<MetalSubmitQueue::Submit::TrackedBuffer> CommitEmptyMetal4Recording(MetalDevice& device)
    {
        auto recording = std::make_unique<Metal4Recording>();
        auto tracked =
            device.TrackFrameRecording(std::move(recording), IDevice::QueueType::Graphics, device.m_FrameSemaphore);
        device.CommitTrackedRecording(device.GetMetal4Context()->GetQueue(IDevice::QueueType::Graphics), tracked);
        return tracked;
    }

    static void RetireTrackedIfUnclaimed(MetalDevice& device, MetalSubmitQueue::Submit::TrackedBuffer& tracked)
    {
        if (!tracked.RetirementClaimed.exchange(true, std::memory_order_acq_rel))
        {
            device.RetireTrackedCommandBuffer(tracked, nullptr);
        }
    }
};
} // namespace GameEngine::Rendering

using namespace GameEngine::Rendering;

namespace
{

struct ScopedMetalCompatibility
{
    bool HadValue = std::getenv("GE_FORCE_COMPAT") != nullptr;
    std::string Value = HadValue ? std::getenv("GE_FORCE_COMPAT") : "";
    ~ScopedMetalCompatibility()
    {
        if (HadValue) setenv("GE_FORCE_COMPAT", Value.c_str(), 1);
        else unsetenv("GE_FORCE_COMPAT");
    }
    ScopedMetalCompatibility() { setenv("GE_FORCE_COMPAT", "1", 1); }
};

using Tests::CreateHeadlessMetalDevice;

#if RENDERING_HAS_SHADERC
using Tests::CompileGlsl;
#endif

// Metal's own answer for the GPU the engine's device runs on.
bool GpuSamplesBlockCompression(IDevice& device)
{
    return static_cast<MetalDevice&>(device).GetMTLDevice()->supportsBCTextureCompression();
}

constexpr size_t kBc7BlockBytes = 16;
using Bc7Block = std::array<uint8_t, kBc7BlockBytes>;

void WriteBlockBits(Bc7Block& block, uint32_t& bit, uint32_t value, uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i, ++bit)
    {
        if ((value >> i) & 1u)
        {
            block[bit / 8] |= static_cast<uint8_t>(1u << (bit % 8));
        }
    }
}

// A BC7 mode 6 block whose two endpoints are the same color and whose sixteen
// indices are 0, so every texel decodes to exactly (r, g, b, a). Mode 6 keeps
// 7 bits per channel and one shared p-bit per endpoint as the lowest bit, so
// the four channels must all be odd.
Bc7Block SolidBc7Block(uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    Bc7Block block{};
    uint32_t bit = 0;
    constexpr uint32_t kMode6 = 1u << 6;
    WriteBlockBits(block, bit, kMode6, 7);
    for (const uint8_t channel : {r, g, b, a})
    {
        WriteBlockBits(block, bit, channel >> 1, 7); // endpoint 0
        WriteBlockBits(block, bit, channel >> 1, 7); // endpoint 1
    }
    WriteBlockBits(block, bit, 1u, 1); // p-bit, endpoint 0
    WriteBlockBits(block, bit, 1u, 1); // p-bit, endpoint 1
    // The 63 index bits stay 0.
    return block;
}

// The color a test chain's block of shade `shade` decodes to in `format`.
// For BC7 every channel stays odd, as SolidBc7Block needs. BC4 stores only red,
// and the sampler returns it as (red, 0, 0, 1).
std::array<uint8_t, 4> BcShadeColor(TextureFormat format, uint8_t shade)
{
    if (format == TextureFormat::BC4_UNORM)
    {
        return {shade, 0, 0, 255};
    }
    return {shade, static_cast<uint8_t>(256 - shade), 129, 255};
}

// One block of `format` (BC7_UNORM, 16 bytes, or BC4_UNORM, 8 bytes) whose
// every texel decodes to exactly BcShadeColor(format, shade). A BC4 block
// whose two endpoints are equal is in its six-value mode, where index 0 is
// endpoint 0 itself; its 48 index bits stay 0.
std::vector<uint8_t> SolidBcBlock(TextureFormat format, uint8_t shade)
{
    if (format == TextureFormat::BC4_UNORM)
    {
        std::vector<uint8_t> block(BytesPerBlock(format), 0);
        block[0] = shade; // endpoint 0
        block[1] = shade; // endpoint 1
        return block;
    }
    const std::array<uint8_t, 4> color = BcShadeColor(format, shade);
    const Bc7Block solid = SolidBc7Block(color[0], color[1], color[2], color[3]);
    return std::vector<uint8_t>(solid.begin(), solid.end());
}

struct BcMipChain
{
    std::vector<std::vector<uint8_t>> Levels; // block bytes of each level, as uploaded
    std::vector<uint8_t> FirstBlockShades;    // the shade of each level's top-left block
    std::vector<uint8_t> LastBlockShades;     // the shade of each level's bottom-right block
};

// Fills a `format` texture (BC7_UNORM or BC4_UNORM) of `width` x `height` and
// `mipLevels` levels, every 4x4 block a distinct solid color, the way
// TextureService uploads a cooked BC artifact: UploadTextureMips, each level
// tightly packed.
BcMipChain UploadDistinctBcMipChain(IDevice& device, TextureHandle texture, TextureFormat format, uint32_t width,
                                    uint32_t height, uint32_t mipLevels)
{
    BcMipChain chain;
    chain.Levels.resize(mipLevels);
    std::vector<TextureMipUploadEntry> entries(mipLevels);
    uint8_t shade = 1;
    for (uint32_t mip = 0; mip < mipLevels; ++mip)
    {
        const uint32_t levelWidth = std::max(1u, width >> mip);
        const uint32_t levelHeight = std::max(1u, height >> mip);
        const uint32_t blocks = ((levelWidth + kBlockCompressedBlockDim - 1) / kBlockCompressedBlockDim) *
                                ((levelHeight + kBlockCompressedBlockDim - 1) / kBlockCompressedBlockDim);
        chain.FirstBlockShades.push_back(shade);
        for (uint32_t block = 0; block < blocks; ++block, shade += 2)
        {
            const std::vector<uint8_t> solid = SolidBcBlock(format, shade);
            chain.Levels[mip].insert(chain.Levels[mip].end(), solid.begin(), solid.end());
        }
        chain.LastBlockShades.push_back(static_cast<uint8_t>(shade - 2));
        entries[mip] = {chain.Levels[mip].data(), chain.Levels[mip].size(), levelWidth, levelHeight};
    }
    UploadTextureMips(&device, texture, entries.data(), mipLevels, format);
    return chain;
}

} // namespace

TEST(MetalResources, BufferUpdateCopyReadback)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    constexpr size_t kSize = 256;
    BufferDesc desc{};
    desc.size = kSize;
    desc.usage = static_cast<uint32_t>(BufferUsage::TransferSrc | BufferUsage::TransferDst);
    BufferHandle src = device->CreateBuffer(desc);
    BufferHandle dst = device->CreateBuffer(desc);
    ASSERT_TRUE(src.IsValid());
    ASSERT_TRUE(dst.IsValid());

    std::vector<uint8_t> pattern(kSize);
    for (size_t i = 0; i < kSize; ++i)
    {
        pattern[i] = static_cast<uint8_t>(i * 7 + 3);
    }
    device->UpdateBuffer(src, 0, kSize, pattern.data());

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    cl->CopyBuffer(src, dst, kSize);
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->WaitForIdle();

    const uint8_t* mapped = static_cast<const uint8_t*>(device->MapBuffer(dst));
    ASSERT_NE(mapped, nullptr);
    EXPECT_EQ(std::memcmp(mapped, pattern.data(), kSize), 0);
    device->UnmapBuffer(dst);

    device->DestroyBuffer(src);
    device->DestroyBuffer(dst);
    device->Shutdown();
}

// UpdateBufferRanges is all or nothing: a batch that carries one invalid
// non-empty range (out of bounds, offset + size wrapping, or no data) writes
// none of its ranges, as on Vulkan. GPUScene uploads its instance and scatter
// rows this way, so a valid prefix landing ahead of a bad range would leave a
// half-applied batch on the GPU.
TEST(MetalResources, UpdateBufferRangesWritesAWholeBatchOrNothing)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    constexpr size_t kSize = 256;
    BufferDesc desc{};
    desc.size = kSize;
    desc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
    desc.memoryUsage = BufferMemoryUsage::Upload;
    BufferHandle buffer = device->CreateBuffer(desc);
    ASSERT_TRUE(buffer.IsValid());

    std::array<uint8_t, kSize> expected{};
    expected.fill(0xA5);
    device->UpdateBuffer(buffer, 0, expected.size(), expected.data());

    // A valid sparse batch lands every range and leaves the gaps alone; an
    // empty range with no data is skipped, not rejected.
    const std::array<uint8_t, 4> value{1, 2, 3, 4};
    const std::array<BufferUpdateRange, 4> valid{{
        {252, value.size(), value.data()}, {0, value.size(), value.data()},
        {63, value.size(), value.data()}, {128, 0, nullptr}}};
    device->UpdateBufferRanges(buffer, valid);
    for (const BufferUpdateRange& range : valid)
    {
        if (range.size != 0)
        {
            std::memcpy(expected.data() + range.offset, range.data, range.size);
        }
    }
    const uint8_t* mapped = static_cast<const uint8_t*>(device->MapBuffer(buffer));
    ASSERT_NE(mapped, nullptr);
    EXPECT_EQ(std::memcmp(mapped, expected.data(), kSize), 0) << "the valid sparse batch did not land as written";

    // Each batch below leads with a valid range; the later bad range must stop
    // it from landing. The buffer is reset before each batch, so a failure
    // names its own batch and not one an earlier batch broke.
    const std::array<uint8_t, 4> badValue{9, 9, 9, 9};
    const std::array<BufferUpdateRange, 2> pastTheEnd{{
        {0, badValue.size(), badValue.data()}, {kSize - 1, value.size(), value.data()}}};
    const std::array<BufferUpdateRange, 2> wrapping{{
        {0, badValue.size(), badValue.data()}, {SIZE_MAX, value.size(), value.data()}}};
    const std::array<BufferUpdateRange, 2> noData{{
        {0, badValue.size(), badValue.data()}, {32, 1, nullptr}}};
    const std::array<std::pair<const char*, std::span<const BufferUpdateRange>>, 3> rejected{{
        {"a range past the end", pastTheEnd}, {"a wrapping offset", wrapping}, {"a range with no data", noData}}};
    for (const auto& [why, batch] : rejected)
    {
        device->UpdateBuffer(buffer, 0, expected.size(), expected.data());
        device->UpdateBufferRanges(buffer, batch);
        EXPECT_EQ(std::memcmp(mapped, expected.data(), kSize), 0)
            << "a batch with " << why << " still wrote its valid prefix";
    }

    device->UnmapBuffer(buffer);
    device->DestroyBuffer(buffer);
    device->Shutdown();
}

// Metal buffers are shared storage. The device reports where one landed, so
// MeshGPURegistry's pool-residency log (which stays silent while the backend
// cannot answer) reports on Metal as it does on Vulkan.
TEST(MetalResources, BufferMemoryResidencyReportsSharedStorage)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    EXPECT_FALSE(device->GetBufferMemoryResidency(BufferHandle{}).reported)
        << "an unknown buffer must be unreported, not a buffer with no device-local memory";

    BufferDesc desc{};
    desc.size = 64 * 1024;
    desc.usage = static_cast<uint32_t>(BufferUsage::Vertex);
    desc.memoryUsage = BufferMemoryUsage::UploadDeviceLocalPreferred;
    desc.debugName = "MetalResidencyProbe";
    BufferHandle buffer = device->CreateBuffer(desc);
    ASSERT_TRUE(buffer.IsValid());

    const IDevice::BufferMemoryResidency residency = device->GetBufferMemoryResidency(buffer);
    MTL::Device* mtl = static_cast<MetalDevice&>(*device).GetMTLDevice();
    EXPECT_TRUE(residency.reported);
    EXPECT_TRUE(residency.hostVisible) << "shared storage is CPU-visible";
    EXPECT_TRUE(residency.hostCoherent) << "shared storage needs no flush";
    EXPECT_EQ(residency.deviceLocal, mtl->hasUnifiedMemory())
        << "shared storage is the GPU's own memory exactly when memory is unified";
    EXPECT_GT(residency.heapSizeBytes, 0u);
    const auto& topology = device->GetCapabilities().memoryTopology;
    ASSERT_TRUE(topology.has_value());
    if (residency.deviceLocal)
    {
        EXPECT_EQ(residency.heapSizeBytes, topology->deviceLocalHeapBytesTotal)
            << "a device-local buffer lands in the heap the topology declares";
    }

    device->DestroyBuffer(buffer);
    EXPECT_FALSE(device->GetBufferMemoryResidency(buffer).reported) << "a destroyed buffer must be unreported";
    device->Shutdown();
}

TEST(MetalResources, MemoryResidencyReportReturnsLiveHeapBudget)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    const IDevice::MemoryResidencyReport report = device->GetMemoryResidencyReport();
    ASSERT_FALSE(report.heaps.empty());
    const IDevice::MemoryHeapUse& heap = report.heaps.front();
    EXPECT_TRUE(heap.deviceLocal);
    EXPECT_GT(heap.sizeBytes, 0u);
    EXPECT_EQ(heap.budgetBytes, heap.sizeBytes);
    EXPECT_LE(heap.usageBytes, heap.sizeBytes * 2u);
    device->Shutdown();
}

TEST(MetalResources, FillBufferArbitraryU32)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    constexpr size_t kCount = 64;
    BufferDesc desc{};
    desc.size = kCount * 4;
    desc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
    BufferHandle buffer = device->CreateBuffer(desc);
    ASSERT_TRUE(buffer.IsValid());

    constexpr uint32_t kValue = 0xDEADBEEFu; // not byte-replicable: exercises the compute path
    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    cl->FillBuffer(buffer, 0, desc.size, kValue);
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->WaitForIdle();

    const uint32_t* mapped = static_cast<const uint32_t*>(device->MapBuffer(buffer));
    ASSERT_NE(mapped, nullptr);
    for (size_t i = 0; i < kCount; ++i)
    {
        ASSERT_EQ(mapped[i], kValue) << "element " << i;
    }
    device->DestroyBuffer(buffer);
    device->Shutdown();
}

TEST(MetalResources, TextureUploadAndReadback)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    constexpr uint32_t kDim = 4;
    TextureDesc texDesc{};
    texDesc.width = kDim;
    texDesc.height = kDim;
    texDesc.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    texDesc.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferSrc |
                                          TextureUsage::TransferDst);
    TextureHandle texture = device->CreateTexture(texDesc);
    ASSERT_TRUE(texture.IsValid());

    std::vector<uint8_t> pixels(kDim * kDim * 4);
    for (size_t i = 0; i < pixels.size(); ++i)
    {
        pixels[i] = static_cast<uint8_t>(i * 5 + 1);
    }

    IDevice::TextureUploadRequest request{};
    request.Texture = texture;
    request.Pixels = pixels.data();
    request.Width = kDim;
    request.Height = kDim;
    request.RowPitchBytes = kDim * 4;
    const IDevice::GpuSyncToken token = device->SubmitTextureUploads(&request, 1);
    ASSERT_TRUE(token.IsValid());
    ASSERT_TRUE(device->WaitGpuSyncToken(token, 5'000'000'000ull));

    BufferDesc readbackDesc{};
    readbackDesc.size = pixels.size();
    readbackDesc.usage = static_cast<uint32_t>(BufferUsage::TransferDst);
    BufferHandle readback = device->CreateBuffer(readbackDesc);
    ASSERT_TRUE(readback.IsValid());

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    cl->CopyTextureToBuffer(texture, readback, kDim, kDim);
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->WaitForIdle();

    const uint8_t* mapped = static_cast<const uint8_t*>(device->MapBuffer(readback));
    ASSERT_NE(mapped, nullptr);
    EXPECT_EQ(std::memcmp(mapped, pixels.data(), pixels.size()), 0);

    device->DestroyBuffer(readback);
    device->DestroyTexture(texture);
    device->Shutdown();
}

class MetalTextureBatchUpload : public ::testing::TestWithParam<TextureFormat> {};

TEST_P(MetalTextureBatchUpload, PaddedAndTightSourcesEndAtTheLastStoredByte)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
        GTEST_SKIP() << "Metal backend unavailable";
    const TextureFormat format = GetParam();
    if (IsBlockCompressedFormat(format) && !device->GetCapabilities().SupportsBlockFormat(format))
        GTEST_SKIP() << "Texture compression format unavailable";

    TextureDesc desc{};
    desc.width = 7;
    desc.height = 9;
    desc.format = static_cast<uint32_t>(format);
    desc.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferSrc | TextureUsage::TransferDst);
    const auto texture = device->CreateTexture(desc);
    ASSERT_TRUE(texture.IsValid());
    TextureDesc prefix = desc;
    prefix.width = prefix.height = 1;
    prefix.format = static_cast<uint32_t>(TextureFormat::R8_UNORM);
    const auto first = device->CreateTexture(prefix);
    ASSERT_TRUE(first.IsValid());
    const uint8_t prefixPixel = 17;
    const auto rows = ComputeTightCopyRows(format, desc.width, desc.height);
    std::vector<uint8_t> expected(rows.RowBytes * rows.RowCount);
    const auto readback = device->CreateReadbackBuffer(expected.size());
    ASSERT_TRUE(readback.IsValid());

    const size_t page = static_cast<size_t>(getpagesize());
    auto* memory = static_cast<uint8_t*>(mmap(nullptr, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0));
    ASSERT_NE(static_cast<void*>(memory), MAP_FAILED);
    ASSERT_EQ(mprotect(memory + page, page, PROT_NONE), 0);
    for (const size_t pitch : {rows.RowBytes * 2, size_t{0}})
    {
        const size_t stride = pitch ? pitch : rows.RowBytes;
        const size_t bytes = stride * (rows.RowCount - 1) + rows.RowBytes;
        ASSERT_LE(bytes, page);
        auto* source = memory + page - bytes;
        for (uint32_t row = 0; row < rows.RowCount; ++row)
            for (size_t byte = 0; byte < rows.RowBytes; ++byte)
                source[stride * row + byte] = expected[rows.RowBytes * row + byte] =
                    static_cast<uint8_t>(31 * row + byte + pitch);
        const IDevice::TextureUploadRequest batch[] = {
            {first, &prefixPixel, 1, 1, 1},
            {texture, source, desc.width, desc.height, pitch}
        };
        auto token = device->SubmitTextureUploads(batch, 2);
        ASSERT_TRUE(token.IsValid());
        ASSERT_TRUE(device->WaitGpuSyncToken(token, 5'000'000'000ull));
        auto commands = device->CreateCommandList(IDevice::QueueType::Graphics);
        commands->Begin();
        commands->CopyTextureSubresourceToBuffer(texture, 0, 0, readback, desc.width, desc.height);
        commands->End();
        device->ExecuteCommandLists({commands.get()});
        device->WaitForIdle();
        const auto* pixels = static_cast<const uint8_t*>(device->MapBuffer(readback));
        ASSERT_NE(pixels, nullptr);
        EXPECT_TRUE(std::equal(expected.begin(), expected.end(), pixels));
        device->UnmapBuffer(readback);
    }
    munmap(memory, 2 * page);
    device->DestroyBuffer(readback);
    device->DestroyTexture(texture);
    device->DestroyTexture(first);
}

INSTANTIATE_TEST_SUITE_P(Metal, MetalTextureBatchUpload, ::testing::Values(
    TextureFormat::RGBA8_UNORM, TextureFormat::BC1_UNORM, TextureFormat::BC3_UNORM, TextureFormat::BC3_SRGB,
    TextureFormat::BC7_UNORM, TextureFormat::ASTC_4x4_UNORM, TextureFormat::ETC2_RGBA8_UNORM));

TEST(MetalDeviceCapabilities, ReopeningTheSameGpuReusesItsConcurrentFileQueue)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device || !device->GetCapabilities().supportsDirectGpuFileIo)
        GTEST_SKIP() << "Metal direct file reads unavailable";

    const auto queue = NS::RetainPtr(MetalDeviceTestAccess::DirectFileQueue(*device));
    ASSERT_TRUE(queue);
    const auto gpu = device->GetNativeDeviceHandle();
    device.reset();
    device = CreateHeadlessMetalDevice();
    ASSERT_TRUE(device);
    if (device->GetNativeDeviceHandle() != gpu)
        GTEST_SKIP() << "Default GPU changed during the test";
    EXPECT_TRUE(device->GetCapabilities().supportsDirectGpuFileIo);
    EXPECT_EQ(MetalDeviceTestAccess::DirectFileQueue(*device), queue.get());
}

// The texture service publishes this capability to the asset layer, which
// adopts a block-compressed cook artifact only when it is true: a device that
// reports false loads every texture as RGBA8, four to eight times the bytes.
TEST(MetalDeviceCapabilities, BlockCompressionIsWhatTheGpuReports)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    EXPECT_EQ(device->GetCapabilities().supportsTextureCompressionBC, GpuSamplesBlockCompression(*device));
    device->Shutdown();
}

// TemporalAANode runs the TAA upscaling resolve's tile form where this is true. Metal names every Apple GPU "Apple ...".
// This host has only Apple GPUs, so a constant true also passes here; an Intel Mac runs the false half.
TEST(MetalDeviceCapabilities, AnAppleGpuPrefersSharedMemoryNeighborhoods)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    const std::string_view gpuName = static_cast<MetalDevice&>(*device).GetMTLDevice()->name()->utf8String();
    EXPECT_EQ(device->GetCapabilities().prefersSharedMemoryNeighborhoods, gpuName.starts_with("Apple")) << gpuName;
    device->Shutdown();
}

// The depth pyramid builds in two dispatches only when this size holds its finalize pass's
// threadgroup memory. A device that reports 0 gets the per-mip chain on every frame.
TEST(MetalDeviceCapabilities, ComputeSharedMemoryIsWhatTheGpuReports)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    const uint32_t reported = device->GetCapabilities().maxComputeSharedMemorySize;
    EXPECT_GT(reported, 0u);
    EXPECT_EQ(reported, static_cast<MetalDevice&>(*device).GetMTLDevice()->maxThreadgroupMemoryLength());
    device->Shutdown();
}

// Metal has no query for texture sizes: the GPU family gives them (Apple's feature set tables). The device reports
// its family's limits, not WebGPU's floor; a texture at each limit is made and a texture past it is refused.
TEST(MetalDeviceCapabilities, TextureLimitsAreTheGpuFamilysAndCreateTextureHoldsToThem)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    MTL::Device* gpu = static_cast<MetalDevice&>(*device).GetMTLDevice();
    const bool wide2DTextures = gpu->supportsFamily(MTL::GPUFamilyApple3) || gpu->supportsFamily(MTL::GPUFamilyMac2);
    const RenderingDeviceCapabilities& caps = device->GetCapabilities();
    RecordProperty("maxTextureDimension2D", std::to_string(caps.maxTextureDimension2D));
    RecordProperty("maxTextureArrayLayers", std::to_string(caps.maxTextureArrayLayers));
    RecordProperty("maxTextureDimension3D", std::to_string(caps.maxTextureDimension3D));
    RecordProperty("deviceName", gpu->name()->utf8String());
    EXPECT_EQ(caps.maxTextureDimension2D, wide2DTextures ? 16384u : 8192u);
    EXPECT_EQ(caps.maxTextureArrayLayers, 2048u);
    EXPECT_EQ(caps.maxTextureDimension3D, 2048u);
    Tests::ExpectCreateTextureHoldsToTheTextureLimits(*device);
    device->Shutdown();
}

namespace
{
// A cooked BC level is tightly packed rows of 4x4 blocks (row pitch 0 in
// UploadTextureMips), ceil(width / 4) blocks to a row. Every level must land
// whole in both directions. The 10x6 level is two block rows of three blocks,
// so a row pitch that rounds the width down, or counts the wrong number of
// bytes per block, moves the second row. The 2x1 and 1x1 tails are one partial
// block each. The region is non-square, so a swapped width and height cannot
// pass.
void ExpectTightlyPackedBcMipChainRoundTrips(TextureFormat format)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    if (!GpuSamplesBlockCompression(*device))
    {
        device->Shutdown();
        GTEST_SKIP() << "This GPU does not sample BC";
    }

    constexpr uint32_t kWidth = 20;
    constexpr uint32_t kHeight = 12;
    constexpr uint32_t kMipLevels = 5; // 20x12, 10x6, 5x3, 2x1, 1x1
    TextureDesc texDesc{};
    texDesc.width = kWidth;
    texDesc.height = kHeight;
    texDesc.mipLevels = kMipLevels;
    texDesc.format = static_cast<uint32_t>(format);
    texDesc.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferSrc |
                                          TextureUsage::TransferDst);
    TextureHandle texture = device->CreateTexture(texDesc);
    ASSERT_TRUE(texture.IsValid());
    const std::vector<std::vector<uint8_t>> levels =
        UploadDistinctBcMipChain(*device, texture, format, kWidth, kHeight, kMipLevels).Levels;

    size_t totalBytes = 0;
    for (const auto& level : levels)
    {
        totalBytes += level.size();
    }
    BufferDesc readbackDesc{};
    readbackDesc.size = totalBytes;
    readbackDesc.usage = static_cast<uint32_t>(BufferUsage::TransferDst);
    BufferHandle readback = device->CreateBuffer(readbackDesc);
    ASSERT_TRUE(readback.IsValid());

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    size_t offset = 0;
    for (uint32_t mip = 0; mip < kMipLevels; ++mip)
    {
        cl->CopyTextureSubresourceToBuffer(texture, mip, 0, readback, std::max(1u, kWidth >> mip),
                                           std::max(1u, kHeight >> mip), 0, 0, offset, 0);
        offset += levels[mip].size();
    }
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->WaitForIdle();

    const uint8_t* mapped = static_cast<const uint8_t*>(device->MapBuffer(readback));
    ASSERT_NE(mapped, nullptr);
    offset = 0;
    for (uint32_t mip = 0; mip < kMipLevels; ++mip)
    {
        EXPECT_EQ(std::memcmp(mapped + offset, levels[mip].data(), levels[mip].size()), 0) << "mip " << mip;
        offset += levels[mip].size();
    }
    device->UnmapBuffer(readback);

    device->DestroyBuffer(readback);
    device->DestroyTexture(texture);
    device->Shutdown();
}
} // namespace

// BC7: 16-byte blocks.
TEST(MetalResources, TightlyPackedBc7MipChainUploadsAndReadsBackEveryLevel)
{
    ExpectTightlyPackedBcMipChainRoundTrips(TextureFormat::BC7_UNORM);
}

// BC4: 8-byte blocks, as BC1 has. A row that sizes every block at 16 bytes
// passes for BC7 and fails here.
TEST(MetalResources, TightlyPackedBc4MipChainUploadsAndReadsBackEveryLevel)
{
    ExpectTightlyPackedBcMipChainRoundTrips(TextureFormat::BC4_UNORM);
}

// A zero slice pitch means tightly packed slices: ceil(height / 4) rows of
// blocks, not `height` rows. Only a copy of more than one slice reads it, so
// this copies an 8x8x2 BC4 volume (two rows of two blocks per slice) up and
// back down in one copy each way, with zero row and slice pitches. The source
// and readback buffers are four slices long, so a slice pitch counted in texel
// rows still copies inside them and the test fails on the bytes, not on a
// bounds check.
TEST(MetalResources, TightlyPackedBc4VolumeCopiesEverySlice)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    if (!GpuSamplesBlockCompression(*device))
    {
        device->Shutdown();
        GTEST_SKIP() << "This GPU does not sample BC";
    }

    constexpr uint32_t kDim = 8;
    constexpr uint32_t kSlices = 2;
    constexpr size_t kSliceBytes = 2 * 2 * 8; // two rows of two 8-byte blocks
    constexpr size_t kBufferBytes = kSliceBytes * kDim; // room for slices kDim rows apart
    TextureDesc texDesc{};
    texDesc.width = kDim;
    texDesc.height = kDim;
    texDesc.depth = kSlices;
    texDesc.format = static_cast<uint32_t>(TextureFormat::BC4_UNORM);
    texDesc.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferSrc |
                                          TextureUsage::TransferDst);
    TextureHandle texture = device->CreateTexture(texDesc);
    ASSERT_TRUE(texture.IsValid());

    std::vector<uint8_t> blocks(kBufferBytes, 0);
    for (size_t block = 0; block < kSlices * kSliceBytes / 8; ++block)
    {
        const std::vector<uint8_t> solid = SolidBcBlock(TextureFormat::BC4_UNORM, static_cast<uint8_t>(block * 2 + 1));
        std::copy(solid.begin(), solid.end(), blocks.begin() + static_cast<std::ptrdiff_t>(block * 8));
    }
    BufferDesc bufferDesc{};
    bufferDesc.size = kBufferBytes;
    bufferDesc.usage = static_cast<uint32_t>(BufferUsage::TransferSrc | BufferUsage::TransferDst);
    BufferHandle source = device->CreateBuffer(bufferDesc);
    BufferHandle readback = device->CreateBuffer(bufferDesc);
    ASSERT_TRUE(source.IsValid());
    ASSERT_TRUE(readback.IsValid());
    device->UpdateBuffer(source, 0, kBufferBytes, blocks.data());

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    cl->CopyBufferToTextureSubresource(source, texture, 0, 0, kDim, kDim, 0, 0, kSlices, 0);
    cl->CopyTextureSubresourceToBuffer(texture, 0, 0, readback, kDim, kDim, 0, 0, 0, 0, kSlices, 0);
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->WaitForIdle();

    const uint8_t* mapped = static_cast<const uint8_t*>(device->MapBuffer(readback));
    ASSERT_NE(mapped, nullptr);
    for (uint32_t slice = 0; slice < kSlices; ++slice)
    {
        EXPECT_EQ(std::memcmp(mapped + slice * kSliceBytes, blocks.data() + slice * kSliceBytes, kSliceBytes), 0)
            << "slice " << slice;
    }
    device->UnmapBuffer(readback);

    device->DestroyBuffer(readback);
    device->DestroyBuffer(source);
    device->DestroyTexture(texture);
    device->Shutdown();
}

TEST(MetalResources, TimelineSemaphoreSignalAndWait)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    SemaphoreHandle semaphore = device->CreateTimelineSemaphore(0);
    ASSERT_TRUE(semaphore.IsValid());

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    cl->End();
    ASSERT_TRUE(device->QueueSubmit(IDevice::QueueType::Graphics, {cl.get()}, {}, {{semaphore, 5}}));
    ASSERT_TRUE(device->WaitTimelineSemaphoreValue(semaphore, 5, 5'000'000'000ull));

    uint64_t value = 0;
    ASSERT_TRUE(device->GetTimelineSemaphoreValue(semaphore, value));
    EXPECT_GE(value, 5u);

    // Cross-queue: compute waits on the value the graphics queue published.
    auto computeCl = device->CreateCommandList(IDevice::QueueType::Compute);
    computeCl->Begin();
    computeCl->End();
    ASSERT_TRUE(device->QueueSubmit(IDevice::QueueType::Compute, {computeCl.get()}, {{semaphore, 5}},
                                    {{semaphore, 6}}));
    ASSERT_TRUE(device->WaitTimelineSemaphoreValue(semaphore, 6, 5'000'000'000ull));

    device->DestroySemaphore(semaphore);
    device->Shutdown();
}

TEST(MetalResources, FailedSubmissionRejectsTimelineSuccessAndNewWork)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
        GTEST_SKIP() << "Metal backend unavailable";
    auto& metal = static_cast<MetalDevice&>(*device);
    const auto semaphore = device->CreateTimelineSemaphore(2);
    ASSERT_TRUE(semaphore.IsValid());
    EXPECT_TRUE(device->WaitTimelineSemaphoreValue(semaphore, 2, 0));
    EXPECT_TRUE(device->WaitTimelineSemaphoreValue(semaphore, 2, 1));
    EXPECT_FALSE(device->WaitTimelineSemaphoreValue(semaphore, 3, 0));
    EXPECT_FALSE(device->WaitTimelineSemaphoreValue(semaphore, 3, 1'000'000));

    MetalDeviceTestAccess::FailSubmission(metal);
    EXPECT_EQ(device->GetDeviceHealth(), DeviceHealth::Failed);
    if (device->GetDeviceHealth() == DeviceHealth::Failed)
    {
        EXPECT_FALSE(device->WaitTimelineSemaphoreValue(semaphore, 3));
        EXPECT_FALSE(device->WaitTimelineSemaphoreValue(semaphore, 2, 0));
        uint64_t value = 0;
        EXPECT_FALSE(device->GetTimelineSemaphoreValue(semaphore, value));
        EXPECT_FALSE(device->QueueSubmit(IDevice::QueueType::Graphics, {}, {}, {{semaphore, 3}}));
        EXPECT_FALSE(device->BeginFrame());
        EXPECT_FALSE(device->IsPreviousFrameGraphicsComplete());
    }
    device->DestroySemaphore(semaphore);
    device->Shutdown();
}

TEST(MetalResources, FailedLastGraphicsSubmissionCannotReportCompletion)
{
    class PollingDevice final : public MetalDevice
    {
      public:
        DeviceHealth GetDeviceHealth() const override
        {
            const auto health = MetalDevice::GetDeviceHealth();
            if (std::this_thread::get_id() == PollThread && AfterHealthRead)
                std::exchange(AfterHealthRead, {})();
            return health;
        }

        const std::thread::id PollThread = std::this_thread::get_id();
        mutable std::function<void()> AfterHealthRead;
    };

    PollingDevice device;
    DeviceDesc desc{};
    desc.enableSwapchain = false;
    if (!device.Initialize(desc))
        GTEST_SKIP() << "Metal backend unavailable";
    const auto gate = device.CreateTimelineSemaphore(0);
    ASSERT_TRUE(gate.IsValid());
    auto copy = device.CreateCommandList(IDevice::QueueType::Graphics);
    copy->Begin();
    copy->End();
    ASSERT_TRUE(device.QueueSubmit(IDevice::QueueType::Graphics, {copy.get()}, {{gate, 1}}, {}));

    // After a healthy sample, fail and retire the last held buffer before the poll resumes.
    auto failAndRetire = [&device] {
        MetalDeviceTestAccess::FailSubmission(device);
        device.WaitForIdle();
    };
    device.AfterHealthRead = failAndRetire;
    EXPECT_FALSE(device.IsPreviousFrameGraphicsComplete());
    // A poll that samples outstanding work first returns without reading health.
    device.AfterHealthRead = {};
    failAndRetire();
    EXPECT_FALSE(device.IsPreviousFrameGraphicsComplete());
    device.DestroySemaphore(gate);
    device.Shutdown();
}

TEST(MetalResources, FailedSubmissionInterruptsAnActiveTimelineWait)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
        GTEST_SKIP() << "Metal backend unavailable";
    auto& metal = static_cast<MetalDevice&>(*device);
    const auto semaphore = device->CreateTimelineSemaphore(0);
    ASSERT_TRUE(semaphore.IsValid());
    if (metal.UsesMetal4())
    {
        // The Metal 4 path has no native completion to inject from; a thread stands in for it.
        std::thread injector([&metal] {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            MetalDeviceTestAccess::FailSubmission(metal);
        });
        EXPECT_FALSE(device->WaitTimelineSemaphoreValue(semaphore, 1));
        injector.join();
        EXPECT_EQ(device->GetDeviceHealth(), DeviceHealth::Failed);
        EXPECT_EQ(MetalDeviceTestAccess::GetSemaphore(metal, semaphore)->signaledValue(), 0u);
        device->DestroySemaphore(semaphore);
        device->Shutdown();
        return;
    }
    auto fault = NS::RetainPtr(metal.GetQueue(IDevice::QueueType::Transfer)->commandBuffer());
    ASSERT_NE(fault.get(), nullptr);
    // Inject a terminal fault from a native completion while the host waits.
    AddCompletedHandler(fault.get(), [&metal](MTL::CommandBuffer*) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        MetalDeviceTestAccess::FailSubmission(metal);
    });
    fault->commit();
    EXPECT_FALSE(device->WaitTimelineSemaphoreValue(semaphore, 1));
    fault->waitUntilCompleted();
    EXPECT_EQ(device->GetDeviceHealth(), DeviceHealth::Failed);
    EXPECT_EQ(MetalDeviceTestAccess::GetSemaphore(metal, semaphore)->signaledValue(), 0u);
    device->DestroySemaphore(semaphore);
    device->Shutdown();
}

TEST(MetalResources, FailedSubmissionCancelsDependentCopiesAndReturnsFramePermits)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
        GTEST_SKIP() << "Metal backend unavailable";
    auto& metal = static_cast<MetalDevice&>(*device);
    const auto gateHandle = device->CreateTimelineSemaphore(0);
    const auto resultHandle = device->CreateTimelineSemaphore(0);
    ASSERT_TRUE(gateHandle.IsValid());
    ASSERT_TRUE(resultHandle.IsValid());
    auto gate = MetalDeviceTestAccess::GetSemaphore(metal, gateHandle);
    auto result = MetalDeviceTestAccess::GetSemaphore(metal, resultHandle);
    struct ReleaseGate
    {
        MTL::SharedEvent* Event;
        ~ReleaseGate() { Event->setSignaledValue(1); }
    } releaseGate{gate.get()};

    auto source = NS::TransferPtr(metal.GetMTLDevice()->newBuffer(sizeof(uint32_t), MTL::ResourceStorageModeShared));
    auto destination = NS::TransferPtr(metal.GetMTLDevice()->newBuffer(sizeof(uint32_t), MTL::ResourceStorageModeShared));
    ASSERT_NE(source.get(), nullptr);
    ASSERT_NE(destination.get(), nullptr);
    *static_cast<uint32_t*>(source->contents()) = 42;
    *static_cast<uint32_t*>(destination->contents()) = 0;
    ASSERT_TRUE(device->BeginFrame());
    auto commandList = device->CreateCommandList(IDevice::QueueType::Graphics);
    commandList->Begin();
    NS::SharedPtr<MTL::CommandBuffer> deferredBuffer;
    BufferHandle engineSource{};
    BufferHandle engineDestination{};
    if (metal.UsesMetal4())
    {
        BufferDesc bufferDesc{};
        bufferDesc.size = sizeof(uint32_t);
        bufferDesc.usage = static_cast<uint32_t>(BufferUsage::TransferSrc | BufferUsage::TransferDst);
        engineSource = device->CreateBuffer(bufferDesc);
        engineDestination = device->CreateBuffer(bufferDesc);
        const uint32_t value = 42;
        const uint32_t zero = 0;
        device->UpdateBuffer(engineSource, 0, sizeof(value), &value);
        device->UpdateBuffer(engineDestination, 0, sizeof(zero), &zero);
        commandList->CopyBuffer(engineSource, engineDestination, sizeof(uint32_t));
        destination = NS::RetainPtr(metal.GetMetalBuffer(engineDestination)->buffer);
    }
    else
    {
        deferredBuffer = NS::TransferPtr(MetalCommandListTestAccess::RetainBuffer(*commandList));
        auto* encoder = MetalCommandListTestAccess::GetBuffer(*commandList)->blitCommandEncoder();
        encoder->copyFromBuffer(source.get(), 0, destination.get(), 0, sizeof(uint32_t));
        encoder->endEncoding();
    }
    commandList->End();
    ASSERT_TRUE(device->QueueSubmit(IDevice::QueueType::Graphics, {commandList.get()},
                                   {{gateHandle, 1}}, {{resultHandle, 1}}));
    device->FinalizeFrame();
    EXPECT_FALSE(MetalDeviceTestAccess::AllBuffersRetired(metal));
    EXPECT_EQ(MetalDeviceTestAccess::FramePermits(metal), MetalDeviceTestAccess::FramesQueuedOnGpu() - 1);
    MetalDeviceTestAccess::FailSubmission(metal);
    EXPECT_EQ(device->GetDeviceHealth(), DeviceHealth::Failed);
    if (device->GetDeviceHealth() == DeviceHealth::Failed)
    {
        device->WaitForIdle();
        EXPECT_TRUE(MetalDeviceTestAccess::AllBuffersRetired(metal));
        EXPECT_EQ(MetalDeviceTestAccess::FramePermits(metal), MetalDeviceTestAccess::FramesQueuedOnGpu());
        EXPECT_EQ(*static_cast<uint32_t*>(destination->contents()), 0u);
        EXPECT_EQ(result->signaledValue(), 0u);
    }
    else
    {
        gate->setSignaledValue(1);
    }
    commandList.reset();
    if (engineSource.IsValid())
    {
        device->DestroyBuffer(engineSource);
        device->DestroyBuffer(engineDestination);
    }
    device->Shutdown();
    device.reset();
    // The native completion can run after the device has been destroyed.
    deferredBuffer.reset();
}

TEST(MetalResources, FailedSubmissionImmediatelyCancelsHeldSubmitsAndReturnsFramePermits)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
        GTEST_SKIP() << "Metal backend unavailable";
    auto& metal = static_cast<MetalDevice&>(*device);
    const SemaphoreHandle gate = device->CreateTimelineSemaphore(0);
    ASSERT_TRUE(gate.IsValid());
    ASSERT_TRUE(device->BeginFrame());
    auto cmd = device->CreateCommandList(IDevice::QueueType::Graphics);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->End();
    ASSERT_TRUE(device->QueueSubmit(IDevice::QueueType::Graphics, {cmd.get()}, {{gate, 1}}, {}));
    device->FinalizeFrame();
    ASSERT_FALSE(MetalDeviceTestAccess::AllBuffersRetired(metal));
    ASSERT_EQ(MetalDeviceTestAccess::FramePermits(metal), MetalDeviceTestAccess::FramesQueuedOnGpu() - 1);

    // Without calling WaitForIdle(), failing the device must cancel held submits and return the permit immediately.
    MetalDeviceTestAccess::FailSubmission(metal);
    EXPECT_TRUE(MetalDeviceTestAccess::AllBuffersRetired(metal));
    EXPECT_EQ(MetalDeviceTestAccess::FramePermits(metal), MetalDeviceTestAccess::FramesQueuedOnGpu());

    device->WaitForIdle();
    device->DestroySemaphore(gate);
    device->Shutdown();
}

TEST(MetalResources, EmptyMetal4RecordingRetiresAndReturnsFramePermit)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
        GTEST_SKIP() << "Metal backend unavailable";
    auto& metal = static_cast<MetalDevice&>(*device);
    if (!metal.UsesMetal4())
    {
        device->Shutdown();
        GTEST_SKIP() << "Metal 4 command path unavailable";
    }
    ASSERT_TRUE(MetalDeviceTestAccess::TryAcquireFramePermit(metal));
    ASSERT_EQ(MetalDeviceTestAccess::FramePermits(metal), MetalDeviceTestAccess::FramesQueuedOnGpu() - 1);

    auto tracked = MetalDeviceTestAccess::CommitEmptyMetal4Recording(metal);
    EXPECT_TRUE(MetalDeviceTestAccess::AllBuffersRetired(metal));
    EXPECT_EQ(MetalDeviceTestAccess::FramePermits(metal), MetalDeviceTestAccess::FramesQueuedOnGpu());

    MetalDeviceTestAccess::RetireTrackedIfUnclaimed(metal, *tracked);
    device->Shutdown();
}

namespace
{
void ConfigureSceneWaitConsumer(RenderGraph::RGFrame& consumer, IDevice::GpuSyncToken tail,
                                IDevice::GpuSyncToken shared)
{
    consumer.SetPhysicalQueueMap(RenderGraph::RGFrame::kIdentityQueueMap);
    consumer.BeginFrame(0);
    consumer.AddSubmissionWait(tail, /*orderedGraphicsFallback=*/true);
    consumer.AddOrderedGraphicsWait(shared);
}

void KeepSceneWaitPass(RenderGraph::RGPassBuilder& pass)
{
    pass.PreventCulling();
}
} // namespace

TEST(MetalResources, RenderGraphPublishesDeclaredWorkBeforeTheUnrelatedTail)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    if (MetalDeviceTestAccess::UsesMetal4(*device))
    {
        GTEST_SKIP() << "Encodes a native event wait and reads MTLCommandBuffer status, which only the Metal 3 path "
                        "has; the GE_METAL_DISABLE_METAL4=1 variant runs it";
    }

    namespace RG = RenderGraph;
    auto& metal = static_cast<MetalDevice&>(*device);
    auto* tailGate = metal.GetMTLDevice()->newSharedEvent();
    ASSERT_NE(tailGate, nullptr);
    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2, 4096);
    RG::RGFrame producer(device.get(), &persistent, &transient, &ring);
    producer.BeginFrame(0);
    producer.AddPass("Shared.Prologue", 0, KeepSceneWaitPass, [](RG::RGContext&) {});
    producer.ExportDeclaredWorkCompletion();
    producer.AddPass("Unrelated.Tail", 1, KeepSceneWaitPass,
                     [tailGate](RG::RGContext& context) {
                         MetalCommandListTestAccess::GetBuffer(*context.Cmd)->encodeWait(tailGate, 1);
                     });
    producer.Execute();

    const auto shared = producer.DeclaredWorkCompletionToken();
    const auto tail = producer.SubmissionToken();
    EXPECT_TRUE(shared.IsValid());
    EXPECT_TRUE(tail.IsValid());
    EXPECT_NE(shared.sem, tail.sem);
    // An independent queue observes the GPU-only signal and forwards it to a
    // host-visible completion. The producer's graphics tail stays gated.
    const auto observed = device->CreateTimelineSemaphore(0);
    EXPECT_TRUE(observed.IsValid());
    if (shared.IsValid() && observed.IsValid())
    {
        constexpr auto kObserverQueue = IDevice::QueueType::Compute;
        auto observer = device->CreateCommandList(kObserverQueue);
        observer->Begin();
        EXPECT_TRUE(observer->EncodeTimelineWait(shared));
        observer->End();
        EXPECT_TRUE(device->QueueSubmit(kObserverQueue, {observer.get()}, {}, {{observed, 1}}));
        EXPECT_TRUE(device->WaitTimelineSemaphoreValue(observed, 1, 2'000'000'000ull));
    }
    uint64_t tailValue = 0;
    EXPECT_TRUE(device->GetTimelineSemaphoreValue(tail.sem, tailValue));
    EXPECT_LT(tailValue, tail.value);

    RG::RGUploadRing graphicsRing(device.get(), 2, 4096);
    RG::RGFrame graphicsConsumer(device.get(), &persistent, &transient, &graphicsRing);
    RG::RGUploadRing computeRing(device.get(), 2, 4096);
    RG::RGFrame computeConsumer(device.get(), &persistent, &transient, &computeRing);
    MTL::CommandBuffer* graphicsBuffer = nullptr;
    MTL::CommandBuffer* computeBuffer = nullptr;
    if (shared.IsValid() && tail.IsValid())
    {
        ConfigureSceneWaitConsumer(graphicsConsumer, tail, shared);
        graphicsConsumer.AddPass("Shared.Graphics", 0, KeepSceneWaitPass,
                                 [&graphicsBuffer](RG::RGContext& context) {
                                     graphicsBuffer = MetalCommandListTestAccess::RetainBuffer(*context.Cmd);
                                 });
        graphicsConsumer.Execute();
        EXPECT_NE(graphicsBuffer, nullptr);
        if (graphicsBuffer)
            EXPECT_GE(graphicsBuffer->status(), MTL::CommandBufferStatusCommitted);

        ConfigureSceneWaitConsumer(computeConsumer, tail, shared);
        computeConsumer.AddComputePass("Shared.Compute", 0, KeepSceneWaitPass,
                                       [&computeBuffer](RG::RGContext& context) {
                                           computeBuffer = MetalCommandListTestAccess::RetainBuffer(*context.Cmd);
                                       });
        // A graphics pass beside the compute pass keeps it on the compute queue (RGGraph::PlaceQueues
        // moves a lone compute pass to the graphics queue).
        computeConsumer.AddPass("Shared.Beside", 0, KeepSceneWaitPass, [](RG::RGContext&) {});
        computeConsumer.Execute();
        EXPECT_NE(computeBuffer, nullptr);
        if (computeBuffer)
            EXPECT_EQ(computeBuffer->status(), MTL::CommandBufferStatusNotEnqueued);
    }

    // Release the tail before a fatal assertion or the graph's teardown.
    tailGate->setSignaledValue(1);
    tailGate->release();
    EXPECT_TRUE(device->WaitTimelineSemaphoreValue(tail.sem, tail.value, 5'000'000'000ull));
    for (auto* buffer : {graphicsBuffer, computeBuffer})
    {
        if (!buffer)
            continue;
        buffer->waitUntilCompleted();
        EXPECT_EQ(buffer->status(), MTL::CommandBufferStatusCompleted);
        buffer->release();
    }
    if (observed.IsValid())
        device->DestroySemaphore(observed);
}

// The draw stream reduces a GPU->CPU readback mirror only when this poll says the
// newest graphics submission has completed: it must read false while a copy into
// the mirror is still pending, and never read true before the copy has landed.
// A caller that reuses memory the GPU may still read (cluster LOD fine page retirement)
// needs a token for the newest graphics submit. Without a graphics timeline it never gets one.
TEST(MetalResources, LastSubmissionTokenCompletesAfterTheGraphicsSubmit)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    EXPECT_FALSE(device->LastSubmissionToken(IDevice::QueueType::Graphics).IsValid()) << "no graphics submit yet";

    uint64_t previous = 0;
    for (int submit = 0; submit < 3; ++submit)
    {
        auto commandList = device->CreateCommandList(IDevice::QueueType::Graphics);
        commandList->Begin();
        commandList->End();
        ASSERT_TRUE(device->QueueSubmit(IDevice::QueueType::Graphics, {commandList.get()}, {}, {}));
        const IDevice::GpuSyncToken token = device->LastSubmissionToken(IDevice::QueueType::Graphics);
        ASSERT_TRUE(token.IsValid()) << "submit " << submit;
        EXPECT_GT(token.value, previous) << "each graphics submit signals a later value";
        previous = token.value;
        ASSERT_TRUE(device->WaitGpuSyncToken(token, 5'000'000'000ull));
        EXPECT_EQ(device->QueryGpuSyncToken(token), IDevice::GpuSyncStatus::Complete);
    }

    // A transfer submit is not graphics work and does not move the graphics token.
    auto transfer = device->CreateCommandList(IDevice::QueueType::Transfer);
    transfer->Begin();
    transfer->End();
    ASSERT_TRUE(device->QueueSubmit(IDevice::QueueType::Transfer, {transfer.get()}, {}, {}));
    EXPECT_EQ(device->LastSubmissionToken(IDevice::QueueType::Graphics).value, previous);
    // Every queue family index is 0, so frames keep every pass on the graphics queue and
    // every queue reports the graphics timeline.
    EXPECT_EQ(device->LastSubmissionToken(IDevice::QueueType::Compute).value, previous);
    EXPECT_EQ(device->LastSubmissionToken(IDevice::QueueType::Transfer).value, previous);
    device->Shutdown();
}

TEST(MetalResources, WaitForIdleGuaranteesLastSubmissionTokenIsComplete)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    constexpr size_t kSize = size_t(16) << 20;
    BufferDesc sourceDesc{};
    sourceDesc.size = kSize;
    sourceDesc.usage = static_cast<uint32_t>(BufferUsage::TransferSrc | BufferUsage::TransferDst);
    BufferHandle source = device->CreateBuffer(sourceDesc);
    BufferHandle mirror = device->CreateReadbackBuffer(kSize, "WaitForIdleTimeline.Mirror");
    SemaphoreHandle explicitTimeline = device->CreateTimelineSemaphore(0);
    ASSERT_TRUE(source.IsValid());
    ASSERT_TRUE(mirror.IsValid());
    ASSERT_TRUE(explicitTimeline.IsValid());

    for (int submit = 0; submit < 64; ++submit)
    {
        const uint64_t signalValue = static_cast<uint64_t>(submit) + 1u;
        auto commandList = device->CreateCommandList(IDevice::QueueType::Graphics);
        commandList->Begin();
        commandList->CopyBuffer(source, mirror, kSize, 0, 0);
        commandList->End();
        const std::vector<std::pair<SemaphoreHandle, uint64_t>> signals = {{explicitTimeline, signalValue}};
        ASSERT_TRUE(device->QueueSubmit(IDevice::QueueType::Graphics, {commandList.get()}, {}, signals));
        const IDevice::GpuSyncToken token = device->LastSubmissionToken(IDevice::QueueType::Graphics);
        const IDevice::GpuSyncToken explicitToken{explicitTimeline, signalValue};
        ASSERT_TRUE(token.IsValid()) << "submit " << submit;
        device->WaitForIdle();
        ASSERT_EQ(device->QueryGpuSyncToken(token), IDevice::GpuSyncStatus::Complete) << "submit " << submit;
        ASSERT_EQ(device->QueryGpuSyncToken(explicitToken), IDevice::GpuSyncStatus::Complete) << "explicit submit " << submit;
    }

    device->DestroySemaphore(explicitTimeline);
    device->DestroyBuffer(mirror);
    device->DestroyBuffer(source);
    device->Shutdown();
}

TEST(MetalResources, PreviousFrameGraphicsCompleteFollowsTheNewestGraphicsSubmission)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    // Nothing submitted yet: no mirror can be stale.
    EXPECT_TRUE(device->IsPreviousFrameGraphicsComplete());

    // Large enough that the copy is still running long after Metal schedules its
    // command buffer (about 0.5 ms on an M4 Max), while the poll below reads in
    // microseconds: a count dropped at commit or schedule time instead of at
    // completion reads complete before the copy has landed.
    constexpr size_t kSize = size_t(64) << 20;
    BufferDesc sourceDesc{};
    sourceDesc.size = kSize;
    sourceDesc.usage = static_cast<uint32_t>(BufferUsage::TransferSrc | BufferUsage::TransferDst);
    BufferHandle source = device->CreateBuffer(sourceDesc);
    BufferHandle mirror = device->CreateReadbackBuffer(kSize, "PreviousFrameComplete.Mirror");
    ASSERT_TRUE(source.IsValid());
    ASSERT_TRUE(mirror.IsValid());
    // Both mapped before the held submission: a fatal check between that
    // submission and the release below would leave the submit queue holding a
    // buffer behind `gate`, and the device teardown would wait on it forever.
    auto* sourceBytes = static_cast<uint8_t*>(device->MapBuffer(source));
    auto* mirrorBytes = static_cast<uint8_t*>(device->MapBuffer(mirror));
    ASSERT_NE(sourceBytes, nullptr);
    ASSERT_NE(mirrorBytes, nullptr);
    std::memset(mirrorBytes, 0, kSize);

    // A copy lands in no defined order, so the check samples the whole range:
    // 4,096 evenly spaced bytes and the last one.
    const auto mirrorHolds = [mirrorBytes](uint8_t value)
    {
        for (size_t offset = 0; offset < kSize; offset += kSize / 4096)
        {
            if (mirrorBytes[offset] != value)
            {
                return false;
            }
        }
        return mirrorBytes[kSize - 1] == value;
    };
    // Spins without sleeping, so the first true is read as soon as it can be.
    const auto pollUntilComplete = [&device]()
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        bool complete = device->IsPreviousFrameGraphicsComplete();
        while (!complete && std::chrono::steady_clock::now() < deadline)
        {
            complete = device->IsPreviousFrameGraphicsComplete();
        }
        return complete;
    };

    // The copy waits on `gate`, so the submit queue holds it uncommitted: it is
    // submitted graphics work that cannot have run.
    constexpr uint8_t kHeldValue = 0x5A;
    std::memset(sourceBytes, kHeldValue, kSize);
    SemaphoreHandle gate = device->CreateTimelineSemaphore(0);
    ASSERT_TRUE(gate.IsValid());
    auto copy = device->CreateCommandList(IDevice::QueueType::Graphics);
    copy->Begin();
    copy->CopyBuffer(source, mirror, kSize);
    copy->End();
    ASSERT_TRUE(device->QueueSubmit(IDevice::QueueType::Graphics, {copy.get()}, {{gate, 1}}, {}));

    EXPECT_FALSE(device->IsPreviousFrameGraphicsComplete());
    EXPECT_TRUE(mirrorHolds(0)) << "the held copy ran";

    auto release = device->CreateCommandList(IDevice::QueueType::Compute);
    release->Begin();
    release->End();
    ASSERT_TRUE(device->QueueSubmit(IDevice::QueueType::Compute, {release.get()}, {}, {{gate, 1}}));

    // Completion is reported from the command buffer's completion handler, which
    // Metal runs asynchronously after the GPU finishes.
    ASSERT_TRUE(pollUntilComplete()) << "still incomplete 5 s after the gate opened";
    EXPECT_TRUE(mirrorHolds(kHeldValue)) << "reported complete before the held copy landed";
    device->WaitForIdle();

    // Unheld copies, polled from the moment each is submitted.
    for (uint8_t value = 1; value <= 3; ++value)
    {
        std::memset(sourceBytes, value, kSize);
        auto next = device->CreateCommandList(IDevice::QueueType::Graphics);
        next->Begin();
        next->CopyBuffer(source, mirror, kSize);
        next->End();
        ASSERT_TRUE(device->QueueSubmit(IDevice::QueueType::Graphics, {next.get()}, {}, {}));
        ASSERT_TRUE(pollUntilComplete()) << "copy " << static_cast<int>(value) << " still incomplete after 5 s";
        EXPECT_TRUE(mirrorHolds(value)) << "reported complete before copy " << static_cast<int>(value) << " landed";
        device->WaitForIdle();
    }

    device->UnmapBuffer(mirror);
    device->UnmapBuffer(source);
    device->DestroySemaphore(gate);
    device->DestroyBuffer(source);
    device->DestroyBuffer(mirror);
    device->Shutdown();
}

// A wait on the last graphics submission token returns only after that work and every earlier
// graphics submission have completed on the GPU, as on Vulkan.
TEST(MetalResources, LastGraphicsSubmissionTokenWaitsForTheSubmittedGraphicsWork)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    EXPECT_FALSE(device->LastSubmissionToken(IDevice::QueueType::Graphics).IsValid()) << "a token before the first graphics submission";

    // Large enough that the copy runs for about 0.5 ms, while a wait that does not wait returns in microseconds.
    constexpr size_t kSize = size_t(64) << 20;
    constexpr auto kNoWaitNs = uint64_t(50'000'000);
    constexpr auto kLongWaitNs = uint64_t(5'000'000'000);
    BufferDesc sourceDesc{};
    sourceDesc.size = kSize;
    sourceDesc.usage = static_cast<uint32_t>(BufferUsage::TransferSrc | BufferUsage::TransferDst);
    BufferHandle source = device->CreateBuffer(sourceDesc);
    BufferHandle mirror = device->CreateReadbackBuffer(kSize, "SubmissionToken.Mirror");
    ASSERT_TRUE(source.IsValid());
    ASSERT_TRUE(mirror.IsValid());
    auto* sourceBytes = static_cast<uint8_t*>(device->MapBuffer(source));
    auto* mirrorBytes = static_cast<uint8_t*>(device->MapBuffer(mirror));
    ASSERT_NE(sourceBytes, nullptr);
    ASSERT_NE(mirrorBytes, nullptr);
    std::memset(mirrorBytes, 0, kSize);
    const auto mirrorHolds = [mirrorBytes](uint8_t value)
    {
        for (size_t offset = 0; offset < kSize; offset += kSize / 4096)
        {
            if (mirrorBytes[offset] != value)
            {
                return false;
            }
        }
        return mirrorBytes[kSize - 1] == value;
    };

    // The copy waits on `gate`, so the submit queue holds it uncommitted. No fatal check runs
    // until the gate opens: the device teardown would wait on the held copy forever.
    constexpr uint8_t kHeldValue = 0x5A;
    std::memset(sourceBytes, kHeldValue, kSize);
    SemaphoreHandle gate = device->CreateTimelineSemaphore(0);
    ASSERT_TRUE(gate.IsValid());
    auto copy = device->CreateCommandList(IDevice::QueueType::Graphics);
    copy->Begin();
    copy->CopyBuffer(source, mirror, kSize);
    copy->End();
    ASSERT_TRUE(device->QueueSubmit(IDevice::QueueType::Graphics, {copy.get()}, {{gate, 1}}, {}));
    const IDevice::GpuSyncToken held = device->LastSubmissionToken(IDevice::QueueType::Graphics);
    EXPECT_TRUE(held.IsValid()) << "Metal must publish its graphics submissions as a timeline";
    EXPECT_EQ(device->QueryGpuSyncToken(held), IDevice::GpuSyncStatus::Pending);
    EXPECT_FALSE(device->WaitGpuSyncToken(held, kNoWaitNs)) << "the wait returned before the held copy ran";
    EXPECT_TRUE(mirrorHolds(0)) << "the held copy ran";

    // A recorded list that is never submitted takes no timeline value, so it cannot stall a wait.
    auto unsubmitted = device->CreateCommandList(IDevice::QueueType::Graphics);
    unsubmitted->Begin();
    unsubmitted->CopyBuffer(source, mirror, kSize);
    unsubmitted->End();
    unsubmitted.reset();
    EXPECT_EQ(device->LastSubmissionToken(IDevice::QueueType::Graphics).value, held.value);

    auto release = device->CreateCommandList(IDevice::QueueType::Compute);
    release->Begin();
    release->End();
    ASSERT_TRUE(device->QueueSubmit(IDevice::QueueType::Compute, {release.get()}, {}, {{gate, 1}}));
    ASSERT_TRUE(device->WaitGpuSyncToken(held, kLongWaitNs)) << "still not complete 5 s after the gate opened";
    EXPECT_TRUE(mirrorHolds(kHeldValue)) << "the wait returned before the held copy landed";

    // Copies submitted back to back, each waited on at once: 1 alone, 2 as the last buffer of a
    // two-buffer submit, 3 followed by an empty submit whose token must also cover the copy.
    uint64_t previous = held.value;
    for (uint8_t value = 1; value <= 3; ++value)
    {
        std::memset(sourceBytes, value, kSize);
        auto empty = device->CreateCommandList(IDevice::QueueType::Graphics);
        empty->Begin();
        empty->End();
        auto next = device->CreateCommandList(IDevice::QueueType::Graphics);
        next->Begin();
        next->CopyBuffer(source, mirror, kSize);
        next->End();
        if (value == 2)
        {
            ASSERT_TRUE(device->QueueSubmit(IDevice::QueueType::Graphics, {empty.get(), next.get()}, {}, {}));
        }
        else
        {
            device->ExecuteCommandLists(value == 1 ? std::vector<CommandList*>{next.get()}
                                                   : std::vector<CommandList*>{next.get(), empty.get()});
        }
        const IDevice::GpuSyncToken token = device->LastSubmissionToken(IDevice::QueueType::Graphics);
        EXPECT_GT(token.value, previous);
        previous = token.value;
        ASSERT_TRUE(device->WaitGpuSyncToken(token, kLongWaitNs)) << "copy " << static_cast<int>(value);
        EXPECT_TRUE(mirrorHolds(value)) << "the wait returned before copy " << static_cast<int>(value) << " landed";
    }

    device->UnmapBuffer(mirror);
    device->UnmapBuffer(source);
    device->DestroySemaphore(gate);
    device->DestroyBuffer(source);
    device->DestroyBuffer(mirror);
    device->Shutdown();
}

// After Shutdown and a second Initialize of one device, the new token keeps the value from before
// the shutdown and reads complete, and new graphics work is waited on again.
TEST(MetalResources, LastGraphicsSubmissionTokenContinuesAcrossShutdownAndInitialize)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    constexpr size_t kCount = 1024;
    constexpr uint32_t kValue = 0xDEADBEEFu;
    constexpr auto kLongWaitNs = uint64_t(5'000'000'000);
    const auto fillAndWait = [&device](uint32_t value)
    {
        BufferDesc desc{};
        desc.size = kCount * 4;
        desc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
        BufferHandle buffer = device->CreateBuffer(desc);
        auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
        cl->Begin();
        cl->FillBuffer(buffer, 0, desc.size, value);
        cl->End();
        device->ExecuteCommandLists({cl.get()});
        const IDevice::GpuSyncToken token = device->LastSubmissionToken(IDevice::QueueType::Graphics);
        const bool waited = device->WaitGpuSyncToken(token, kLongWaitNs);
        const auto* mapped = static_cast<const uint32_t*>(device->MapBuffer(buffer));
        const bool filled = mapped != nullptr && mapped[0] == value && mapped[kCount - 1] == value;
        if (mapped != nullptr)
        {
            device->UnmapBuffer(buffer);
        }
        device->DestroyBuffer(buffer);
        return std::pair{token, waited && filled};
    };

    const auto [before, firstFilled] = fillAndWait(kValue);
    EXPECT_TRUE(firstFilled);
    device->Shutdown();

    DeviceDesc desc{};
    desc.preferredAPI = GraphicsAPI::Metal;
    desc.enableSwapchain = false;
    ASSERT_TRUE(device->Initialize(desc));
    const IDevice::GpuSyncToken restarted = device->LastSubmissionToken(IDevice::QueueType::Graphics);
    EXPECT_EQ(restarted.value, before.value) << "the timeline continues across a second Initialize";
    EXPECT_EQ(device->QueryGpuSyncToken(restarted), IDevice::GpuSyncStatus::Complete);

    const auto [after, secondFilled] = fillAndWait(kValue + 1u);
    EXPECT_GT(after.value, before.value);
    EXPECT_TRUE(secondFilled) << "the wait returned before the fill landed after a second Initialize";
    device->Shutdown();

    const auto waitStart = std::chrono::steady_clock::now();
    EXPECT_FALSE(device->WaitGpuSyncToken(after, kLongWaitNs)) << "a token outlives the timeline it names";
    EXPECT_LT(std::chrono::steady_clock::now() - waitStart, std::chrono::seconds(1))
        << "a wait after Shutdown must return at once";
}

// A graphics submit whose last buffer does not signal its timeline value (as a buffer that ends in
// error) does not hang a wait: the value is reached when the graphics work completes, and later
// values still signal.
TEST(MetalResources, LastGraphicsSubmissionTokenReturnsWhenASubmitDoesNotSignalItsValue)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    constexpr size_t kBytes = 4096;
    constexpr auto kLongWaitNs = uint64_t(5'000'000'000);
    auto& metal = static_cast<MetalDevice&>(*device);
    BufferDesc desc{};
    desc.size = kBytes;
    desc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
    BufferHandle buffer = device->CreateBuffer(desc);
    ASSERT_TRUE(buffer.IsValid());
    const auto submitFill = [&device, buffer](uint32_t value)
    {
        auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
        cl->Begin();
        cl->FillBuffer(buffer, 0, kBytes, value);
        cl->End();
        device->ExecuteCommandLists({cl.get()});
        return device->LastSubmissionToken(IDevice::QueueType::Graphics);
    };

    metal.SkipNextGraphicsTimelineSignalForTesting();
    const IDevice::GpuSyncToken newest = submitFill(1u);
    ASSERT_TRUE(newest.IsValid());
    EXPECT_TRUE(device->WaitGpuSyncToken(newest, kLongWaitNs)) << "the newest value was not reached";

    metal.SkipNextGraphicsTimelineSignalForTesting();
    const IDevice::GpuSyncToken skipped = submitFill(2u);
    const IDevice::GpuSyncToken later = submitFill(3u);
    EXPECT_TRUE(device->WaitGpuSyncToken(later, kLongWaitNs)) << "a value after an unsignalled one was not reached";
    EXPECT_EQ(device->QueryGpuSyncToken(skipped), IDevice::GpuSyncStatus::Complete);
    EXPECT_EQ(device->QueryGpuSyncToken(newest), IDevice::GpuSyncStatus::Complete);
    uint64_t reached = 0;
    ASSERT_TRUE(device->GetTimelineSemaphoreValue(later.sem, reached));
    EXPECT_EQ(reached, later.value) << "the timeline is not at the newest value";

    device->DestroyBuffer(buffer);
    device->Shutdown();
}

namespace
{
// Stops `queue` in a job of `pool`. The future is ready when Stop returns, so a test can wait for Stop with a
// timeout. `queue` must stay alive until then.
std::future<void> StopInJob(JobSystem::WorkStealingThreadPool& pool, MetalSubmitQueue& queue)
{
    std::promise<void> stopped;
    std::future<void> result = stopped.get_future();
    pool.EnqueueWork([&queue, stopped = std::move(stopped)]() mutable
                     {
                         queue.Stop();
                         stopped.set_value();
                     });
    return result;
}
} // namespace

// Stop does not wait for the completed handlers, and a handler that runs after Stop and after the
// queue is destroyed still sets the timeline value that its buffer did not signal.
TEST(MetalSubmitQueueTimeline, AHandlerAfterStopReachesTheValueItsBufferDidNotSignal)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    MTL::Device* gpu = static_cast<MetalDevice&>(*device).GetMTLDevice();
    MTL::CommandQueue* commandQueue = gpu->newCommandQueue();
    MTL::SharedEvent* timeline = gpu->newSharedEvent();
    MTL::SharedEvent* hold = gpu->newSharedEvent();
    ASSERT_TRUE(commandQueue != nullptr && timeline != nullptr && hold != nullptr);

    // The GPU holds the buffer until `hold` reaches 1, so none of its completed handlers can run before.
    MTL::CommandBuffer* buffer = commandQueue->commandBuffer()->retain();
    buffer->encodeWait(hold, 1);

    auto queue = std::make_unique<MetalSubmitQueue>();
    queue->Start(commandQueue, static_cast<MetalDevice&>(*device), timeline);
    queue->SkipNextTimelineSignalForTesting();
    MetalSubmitQueue::Submit submit;
    auto tracked = std::make_shared<MetalSubmitQueue::Submit::TrackedBuffer>();
    tracked->Buffer = buffer;
    tracked->RetirementClaimed.store(true);
    submit.Buffers.push_back(std::move(tracked));
    queue->Enqueue(std::move(submit));
    const uint64_t value = queue->LastTimelineValue();
    JobSystem::WorkStealingThreadPool pool(1);
    std::future<void> stopped = StopInJob(pool, *queue);
    const bool stoppedWhileHeld = stopped.wait_for(std::chrono::seconds(3)) == std::future_status::ready;
    if (stoppedWhileHeld)
    {
        queue.reset();
    }
    EXPECT_LT(timeline->signaledValue(), value) << "the value was reached before the hold opened";

    hold->setSignaledValue(1);
    stopped.get();
    queue.reset();
    EXPECT_TRUE(stoppedWhileHeld) << "Stop waited for the completed handlers";
    EXPECT_TRUE(timeline->waitUntilSignaledValue(value, 5000)) << "a handler after Stop did not set the value";

    hold->release();
    timeline->release();
    commandQueue->release();
    device->Shutdown();
}

namespace
{
// A command buffer that fills the first word of `target` with `value` in each byte. It holds one reference for the
// submit queue and one for the caller.
MTL::CommandBuffer* FillCommandBuffer(MTL::CommandQueue& queue, MTL::Buffer& target, uint8_t value)
{
    MTL::CommandBuffer* buffer = queue.commandBuffer();
    MTL::BlitCommandEncoder* blit = buffer->blitCommandEncoder();
    blit->fillBuffer(&target, NS::Range(0, sizeof(uint32_t)), value);
    blit->endEncoding();
    buffer->retain();
    return buffer->retain();
}

std::shared_ptr<MetalSubmitQueue::Submit::TrackedBuffer> TrackRawBuffer(MTL::CommandBuffer* buffer)
{
    auto tracked = std::make_shared<MetalSubmitQueue::Submit::TrackedBuffer>();
    tracked->Buffer = buffer;
    tracked->RetirementClaimed.store(true);
    return tracked;
}

// Enqueues `buffer`, held until `event` reaches `value`. The queue takes one reference of each.
void EnqueueHeld(MetalSubmitQueue& queue, MTL::CommandBuffer& buffer, MTL::SharedEvent& event, uint64_t value)
{
    MetalSubmitQueue::Submit submit;
    submit.Waits.PushBack({event.retain(), value});
    submit.Buffers.push_back(TrackRawBuffer(&buffer));
    queue.Enqueue(std::move(submit));
}

bool AllUncommitted(std::initializer_list<const MTL::CommandBuffer*> buffers)
{
    return std::ranges::all_of(buffers, [](const MTL::CommandBuffer* buffer)
                               { return buffer->status() == MTL::CommandBufferStatusNotEnqueued; });
}

// True when no buffer is committed during `duration`.
bool StayUncommitted(std::initializer_list<const MTL::CommandBuffer*> buffers, std::chrono::milliseconds duration)
{
    const auto end = std::chrono::steady_clock::now() + duration;
    while (std::chrono::steady_clock::now() < end && AllUncommitted(buffers))
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return AllUncommitted(buffers);
}

uint32_t FirstWord(MTL::Buffer& buffer)
{
    return *static_cast<const uint32_t*>(buffer.contents());
}
} // namespace

// A held submit commits before every later submit: before one whose wait is met first and before one with no wait.
TEST(MetalSubmitQueue, AHeldSubmitCommitsBeforeLaterSubmitsWhoseWaitsAreMetFirst)
{
    static constexpr std::chrono::milliseconds kHold{100};
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    MTL::Device* gpu = static_cast<MetalDevice&>(*device).GetMTLDevice();
    MTL::CommandQueue* commandQueue = gpu->newCommandQueue();
    MTL::SharedEvent* gate = gpu->newSharedEvent();
    MTL::Buffer* target = gpu->newBuffer(sizeof(uint32_t), MTL::ResourceStorageModeShared);
    ASSERT_TRUE(commandQueue != nullptr && gate != nullptr && target != nullptr);
    MTL::CommandBuffer* first = FillCommandBuffer(*commandQueue, *target, 1u);
    MTL::CommandBuffer* second = FillCommandBuffer(*commandQueue, *target, 2u);
    MTL::CommandBuffer* third = FillCommandBuffer(*commandQueue, *target, 3u);

    // No fatal check until the gate reaches 2: the queue's teardown would wait on the held submits forever.
    MetalSubmitQueue queue;
    queue.Start(commandQueue, static_cast<MetalDevice&>(*device));
    EnqueueHeld(queue, *first, *gate, 2u);
    EnqueueHeld(queue, *second, *gate, 1u);
    MetalSubmitQueue::Submit unheld;
    unheld.Buffers.push_back(TrackRawBuffer(third));
    queue.Enqueue(std::move(unheld));
    gate->setSignaledValue(1);
    const bool laterHeld = StayUncommitted({second, third}, kHold);
    gate->setSignaledValue(2);
    queue.Flush();
    for (MTL::CommandBuffer* buffer : {first, second, third})
    {
        buffer->waitUntilCompleted();
    }
    queue.Stop();

    EXPECT_TRUE(laterHeld) << "a later submit committed while the first one waited";
    EXPECT_EQ(FirstWord(*target), 0x03030303u) << "the submits ran out of FIFO order";
    for (MTL::CommandBuffer* buffer : {first, second, third})
    {
        buffer->release();
    }
    target->release();
    gate->release();
    commandQueue->release();
    device->Shutdown();
}

// Stop drains the held submits: with a value pending, it returns only after the value is reached and the held
// buffer is committed.
TEST(MetalSubmitQueue, StopWithAPendingValueReturnsOnlyAfterTheHeldSubmitCommits)
{
    static constexpr std::chrono::milliseconds kHold{100};
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    MTL::Device* gpu = static_cast<MetalDevice&>(*device).GetMTLDevice();
    MTL::CommandQueue* commandQueue = gpu->newCommandQueue();
    MTL::SharedEvent* gate = gpu->newSharedEvent();
    MTL::Buffer* target = gpu->newBuffer(sizeof(uint32_t), MTL::ResourceStorageModeShared);
    ASSERT_TRUE(commandQueue != nullptr && gate != nullptr && target != nullptr);
    MTL::CommandBuffer* held = FillCommandBuffer(*commandQueue, *target, 1u);

    auto queue = std::make_unique<MetalSubmitQueue>();
    queue->Start(commandQueue, static_cast<MetalDevice&>(*device));
    EnqueueHeld(*queue, *held, *gate, 1u);
    JobSystem::WorkStealingThreadPool pool(1);
    std::future<void> stopped = StopInJob(pool, *queue);
    const bool stoppedWhilePending = stopped.wait_for(kHold) == std::future_status::ready;
    gate->setSignaledValue(1);
    const bool stoppedAfterValue = stopped.wait_for(std::chrono::seconds(5)) == std::future_status::ready;
    const bool committedAtStop = held->status() != MTL::CommandBufferStatusNotEnqueued;
    stopped.get();
    queue.reset();
    held->waitUntilCompleted();

    EXPECT_FALSE(stoppedWhilePending) << "Stop returned while the held submit waited";
    EXPECT_TRUE(stoppedAfterValue) << "Stop did not return 5 s after the value was reached";
    EXPECT_TRUE(committedAtStop) << "Stop returned before the held buffer was committed";
    EXPECT_EQ(FirstWord(*target), 0x01010101u);
    held->release();
    target->release();
    gate->release();
    commandQueue->release();
    device->Shutdown();
}

// Stop then Start on one queue, as a device rebuild does: the last timeline value is kept, and a submit held after
// the restart takes the next value and commits when its wait is met.
TEST(MetalSubmitQueueTimeline, StopThenStartKeepsTheLastValueAndCommitsHeldSubmits)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    MTL::Device* gpu = static_cast<MetalDevice&>(*device).GetMTLDevice();
    MTL::CommandQueue* commandQueue = gpu->newCommandQueue();
    MTL::SharedEvent* before = gpu->newSharedEvent();
    MTL::SharedEvent* after = gpu->newSharedEvent();
    MTL::SharedEvent* gate = gpu->newSharedEvent();
    MTL::Buffer* target = gpu->newBuffer(sizeof(uint32_t), MTL::ResourceStorageModeShared);
    ASSERT_TRUE(commandQueue != nullptr && before != nullptr && after != nullptr && gate != nullptr &&
                target != nullptr);

    MetalSubmitQueue queue;
    queue.Start(commandQueue, static_cast<MetalDevice&>(*device), before);
    MTL::CommandBuffer* unheld = FillCommandBuffer(*commandQueue, *target, 1u);
    MetalSubmitQueue::Submit submit;
    submit.Buffers.push_back(TrackRawBuffer(unheld));
    queue.Enqueue(std::move(submit));
    const uint64_t last = queue.LastTimelineValue();
    const bool lastReached = before->waitUntilSignaledValue(last, 5000);
    queue.Stop();
    const uint64_t afterStop = queue.LastTimelineValue();

    // The new timeline starts at the last value, as the device's Initialize makes it.
    after->setSignaledValue(last);
    queue.Start(commandQueue, static_cast<MetalDevice&>(*device), after);
    const uint64_t afterStart = queue.LastTimelineValue();
    MTL::CommandBuffer* held = FillCommandBuffer(*commandQueue, *target, 2u);
    EnqueueHeld(queue, *held, *gate, 1u);
    const uint64_t next = queue.LastTimelineValue();
    const bool heldUntilGate = AllUncommitted({held});
    gate->setSignaledValue(1);
    const bool nextReached = after->waitUntilSignaledValue(next, 5000);
    queue.Stop();
    held->waitUntilCompleted();

    EXPECT_TRUE(lastReached);
    EXPECT_EQ(afterStop, last) << "Stop lost the last timeline value";
    EXPECT_EQ(afterStart, last) << "Start lost the last timeline value";
    EXPECT_EQ(next, last + 1u);
    EXPECT_TRUE(heldUntilGate) << "the submit committed before its wait was met";
    EXPECT_TRUE(nextReached) << "the submit held after the restart did not commit";
    EXPECT_EQ(FirstWord(*target), 0x02020202u);
    unheld->release();
    held->release();
    target->release();
    gate->release();
    after->release();
    before->release();
    commandQueue->release();
    device->Shutdown();
}

// A submit with several waits commits only when all are met: in Enqueue when only its first wait is met, and in
// the notification block when its second wait is met before its third.
TEST(MetalSubmitQueue, ASubmitWithSeveralWaitsCommitsOnlyWhenAllAreMet)
{
    static constexpr std::chrono::milliseconds kHold{100};
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    MTL::Device* gpu = static_cast<MetalDevice&>(*device).GetMTLDevice();
    MTL::CommandQueue* commandQueue = gpu->newCommandQueue();
    MTL::SharedEvent* openGate = gpu->newSharedEvent();
    MTL::SharedEvent* firstGate = gpu->newSharedEvent();
    MTL::SharedEvent* secondGate = gpu->newSharedEvent();
    MTL::Buffer* target = gpu->newBuffer(sizeof(uint32_t), MTL::ResourceStorageModeShared);
    ASSERT_TRUE(commandQueue != nullptr && openGate != nullptr && firstGate != nullptr && secondGate != nullptr &&
                target != nullptr);
    MTL::CommandBuffer* held = FillCommandBuffer(*commandQueue, *target, 1u);
    openGate->setSignaledValue(1);

    // No fatal check until the second gate reaches 1: the queue's teardown would wait on the held submit forever.
    MetalSubmitQueue queue;
    queue.Start(commandQueue, static_cast<MetalDevice&>(*device));
    MetalSubmitQueue::Submit submit;
    submit.Waits.PushBack({openGate->retain(), 1u});
    submit.Waits.PushBack({firstGate->retain(), 1u});
    submit.Waits.PushBack({secondGate->retain(), 1u});
    submit.Buffers.push_back(TrackRawBuffer(held));
    queue.Enqueue(std::move(submit));
    const bool heldAtEnqueue = StayUncommitted({held}, kHold);
    firstGate->setSignaledValue(1);
    const bool heldForSecond = StayUncommitted({held}, kHold);
    secondGate->setSignaledValue(1);
    queue.Flush();
    held->waitUntilCompleted();
    queue.Stop();

    EXPECT_TRUE(heldAtEnqueue) << "Enqueue committed the submit while only its first wait was met";
    EXPECT_TRUE(heldForSecond) << "the submit committed while its last wait was unmet";
    EXPECT_EQ(FirstWord(*target), 0x01010101u);
    held->release();
    target->release();
    secondGate->release();
    firstGate->release();
    openGate->release();
    commandQueue->release();
    device->Shutdown();
}

// A frame slot is used again only after every command buffer stamped with it has completed,
// on any queue, and the frame sync timings report that wait.
TEST(MetalFrameSync, ASlotIsReusedOnlyAfterItsCommandBuffersComplete)
{
    static constexpr std::chrono::milliseconds kHold{60};
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    // The compute submit queue holds `held` until `gate` opens. The frame pacing waits only
    // for graphics work, so only the wait for the slot's command buffers can hold for it.
    SemaphoreHandle gate = device->CreateTimelineSemaphore(0);
    ASSERT_TRUE(gate.IsValid());
    auto held = device->CreateCommandList(IDevice::QueueType::Compute);
    held->Begin();
    held->End();
    auto open = device->CreateCommandList(IDevice::QueueType::Graphics);
    open->Begin();
    open->End();
    ASSERT_TRUE(device->BeginFrame());
    ASSERT_TRUE(device->QueueSubmit(IDevice::QueueType::Compute, {held.get()}, {{gate, 1}}, {}));
    device->FinalizeFrame();

    JobSystem::WorkStealingThreadPool pool(1);
    JobSystem::JobCounter opened;
    pool.Run(
        [&device, &open, gate]
        {
            std::this_thread::sleep_for(kHold);
            device->QueueSubmit(IDevice::QueueType::Graphics, {open.get()}, {}, {{gate, 1}});
        },
        opened);
    // The end of frame GetFramesInFlight() - 1 recycles the held buffer's slot and publishes its wait.
    for (uint32_t frame = 1; frame < device->GetFramesInFlight(); ++frame)
    {
        EXPECT_TRUE(device->BeginFrame());
        device->FinalizeFrame();
    }
    pool.Wait(opened);
    device->WaitForIdle();

    IDevice::FrameSyncTimings sync{};
    ASSERT_TRUE(device->GetLastFrameSyncTimings(sync));
    const double holdMs = std::chrono::duration<double, std::milli>(kHold).count();
    EXPECT_GE(sync.beginFrameWaitMs, holdMs / 2);
    device->DestroySemaphore(gate);
    device->Shutdown();
}

// Work submitted between two frames (an upload, a late view) is stamped with the next frame's
// slot. The next BeginFrame must not wait for it: the GPU would idle while the frame records.
TEST(MetalFrameSync, BeginFrameDoesNotWaitForWorkSubmittedBetweenFrames)
{
    static constexpr std::chrono::milliseconds kHold{200};
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    SemaphoreHandle gate = device->CreateTimelineSemaphore(0);
    ASSERT_TRUE(gate.IsValid());
    auto between = device->CreateCommandList(IDevice::QueueType::Graphics);
    between->Begin();
    between->End();
    auto open = device->CreateCommandList(IDevice::QueueType::Compute);
    open->Begin();
    open->End();
    ASSERT_TRUE(device->BeginFrame());
    device->FinalizeFrame();
    // The graphics submit queue holds `between` until `gate` opens.
    ASSERT_TRUE(device->QueueSubmit(IDevice::QueueType::Graphics, {between.get()}, {{gate, 1}}, {}));

    // Opens the gate late, so a BeginFrame that waits for `between` fails and does not hang.
    JobSystem::WorkStealingThreadPool pool(1);
    JobSystem::JobCounter opened;
    pool.Run(
        [&device, &open, gate]
        {
            std::this_thread::sleep_for(kHold);
            device->QueueSubmit(IDevice::QueueType::Compute, {open.get()}, {}, {{gate, 1}});
        },
        opened);
    const auto beginStart = std::chrono::steady_clock::now();
    const bool begun = device->BeginFrame();
    const double beginMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - beginStart).count();
    device->FinalizeFrame();
    pool.Wait(opened);
    device->WaitForIdle();

    EXPECT_TRUE(begun);
    const double holdMs = std::chrono::duration<double, std::milli>(kHold).count();
    EXPECT_LT(beginMs, holdMs / 2) << "BeginFrame waited for work submitted after the previous frame ended";
    device->DestroySemaphore(gate);
    device->Shutdown();
}

namespace
{
// The wall time of one FinalizeFrame call, in milliseconds.
double FinalizeFrameMs(IDevice& device)
{
    const auto start = std::chrono::steady_clock::now();
    device.FinalizeFrame();
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}
} // namespace

// A frame's end waits until the frame before it completes on the GPU, and never for its own
// frame: the main thread records the next frame while one frame runs on the GPU.
TEST(MetalFrameSync, AFrameEndWaitsOnlyForTheFrameBeforeIt)
{
    static constexpr std::chrono::milliseconds kHold{200};
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    auto& metal = static_cast<MetalDevice&>(*device);
    // A command buffer that waits for the gate holds every later frame on the graphics queue.
    MTL::SharedEvent* gate = metal.GetMTLDevice()->newSharedEvent();
    ASSERT_NE(gate, nullptr);
    const SemaphoreHandle heldGate = device->CreateTimelineSemaphore(0);
    if (metal.UsesMetal4())
    {
        // The queue holds a submission that waits for the gate, and every later one behind it.
        ASSERT_TRUE(heldGate.IsValid());
        gate->release();
        gate = MetalDeviceTestAccess::GetSemaphore(metal, heldGate).get();
        gate->retain();
        auto held = device->CreateCommandList(IDevice::QueueType::Graphics);
        held->Begin();
        held->End();
        ASSERT_TRUE(device->QueueSubmit(IDevice::QueueType::Graphics, {held.get()}, {{heldGate, 1}}, {}));
    }
    else
    {
        MTL::CommandBuffer* held = metal.GetQueue(IDevice::QueueType::Graphics)->commandBuffer();
        held->encodeWait(gate, 1);
        held->commit();
    }
    JobSystem::WorkStealingThreadPool pool(1);
    JobSystem::JobCounter opened;
    pool.Run(
        [gate]
        {
            std::this_thread::sleep_for(kHold);
            gate->setSignaledValue(1);
        },
        opened);

    // No frame is on the GPU, so the first frame's end does not wait.
    EXPECT_TRUE(device->BeginFrame());
    const double firstEndMs = FinalizeFrameMs(*device);
    // The first frame stays on the GPU behind the gate, so the second frame's end waits for it.
    EXPECT_TRUE(device->BeginFrame());
    const double secondEndMs = FinalizeFrameMs(*device);
    pool.Wait(opened);
    device->WaitForIdle();

    const double holdMs = std::chrono::duration<double, std::milli>(kHold).count();
    EXPECT_LT(firstEndMs, holdMs / 2) << "the frame end waited for its own frame";
    EXPECT_GE(secondEndMs, holdMs / 2) << "the frame end did not wait for the frame before it";
    gate->release();
    device->DestroySemaphore(heldGate);
    device->Shutdown();
}

// A buffer destroyed between two frames keeps the device's reference past the next BeginFrame,
// until the frame end that recycles its slot: work enqueued between the frames can still read it.
TEST(MetalFrameSync, ABufferDestroyedBetweenFramesStaysAliveUntilItsSlotIsRecycled)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    auto& metal = static_cast<MetalDevice&>(*device);
    BufferDesc desc{};
    desc.size = 256;
    desc.usage = static_cast<uint32_t>(BufferUsage::TransferSrc | BufferUsage::TransferDst);
    BufferHandle buffer = device->CreateBuffer(desc);
    ASSERT_TRUE(buffer.IsValid());
    // The test keeps its own reference, so the count shows whether the device still holds its own.
    MTL::Buffer* object = metal.GetMetalBuffer(buffer)->buffer;
    ASSERT_NE(object, nullptr);
    object->retain();
    const NS::UInteger withDevice = object->retainCount();

    ASSERT_TRUE(device->BeginFrame());
    device->FinalizeFrame();
    device->DestroyBuffer(buffer);
    ASSERT_TRUE(device->BeginFrame());
    EXPECT_EQ(object->retainCount(), withDevice) << "BeginFrame released a buffer destroyed between frames";
    device->FinalizeFrame();

    // Every slot is recycled once within GetFramesInFlight() frame ends.
    for (uint32_t frame = 0; frame < device->GetFramesInFlight(); ++frame)
    {
        ASSERT_TRUE(device->BeginFrame());
        device->FinalizeFrame();
    }
    // Only the test's reference remains: the Metal 4 residency set releases its own with the device's.
    EXPECT_LT(object->retainCount(), withDevice) << "the device kept a buffer destroyed between frames";
    EXPECT_EQ(object->retainCount(), 1u) << "the device kept a buffer destroyed between frames";
    object->release();
    device->Shutdown();
}

// Metal 3 returns command buffers and encoders autoreleased, and each keeps its queue alive. This
// thread's outermost pool never drains, so a reference left in it keeps the queue for the process.
TEST(MetalResources, RecordingLeavesNoAutoreleasedReferenceToTheQueue)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    auto& metal = static_cast<MetalDevice&>(*device);
    if (metal.UsesMetal4())
    {
        GTEST_SKIP() << "Metal 4 creates its command buffers owned, not autoreleased";
    }
    MTL::CommandQueue* queue = metal.GetQueue(IDevice::QueueType::Graphics);
    ASSERT_NE(queue, nullptr);
    const NS::UInteger idleReferences = queue->retainCount();

    TextureDesc targetDesc{};
    targetDesc.width = 4;
    targetDesc.height = 4;
    targetDesc.format = static_cast<uint32_t>(TextureFormat::BGRA8_UNORM);
    targetDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget);
    const TextureHandle target = device->CreateTexture(targetDesc);
    ASSERT_TRUE(target.IsValid());
    BufferDesc bufferDesc{};
    bufferDesc.size = 64;
    bufferDesc.usage = static_cast<uint32_t>(BufferUsage::TransferDst);
    const BufferHandle buffer = device->CreateBuffer(bufferDesc);
    ASSERT_TRUE(buffer.IsValid());

    auto commandList = device->CreateCommandList(IDevice::QueueType::Graphics);
    commandList->Begin();
    commandList->BeginEvent("Recording");
    commandList->FillBuffer(buffer, 0, bufferDesc.size, 7u);
    RenderPassDesc pass{};
    pass.colorTargets[0] = target;
    pass.colorTargetCount = 1;
    pass.clearColor[0] = true;
    pass.depthTarget = INVALID_TEXTURE_HANDLE;
    commandList->BeginRenderPass(pass);
    commandList->EndRenderPass();
    commandList->SetMarker("Marker");
    commandList->EndEvent();
    commandList->End();
    device->ExecuteCommandLists({commandList.get()});
    device->WaitForIdle();
    commandList.reset();

    // The completed handler drops its command buffer on a Metal thread after the wait returns.
    constexpr auto kHandlerRetireTimeout = std::chrono::seconds(2);
    const auto deadline = std::chrono::steady_clock::now() + kHandlerRetireTimeout;
    while (queue->retainCount() != idleReferences && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    EXPECT_EQ(queue->retainCount(), idleReferences)
        << "an autoreleased command buffer or encoder still holds the queue";
    device->DestroyBuffer(buffer);
    device->DestroyTexture(target);
    device->Shutdown();
}

// The last frame's permit can still be out when Shutdown starts. libdispatch aborts when it frees a
// semaphore below its starting value, so Shutdown frees it only after every permit is back.
TEST(MetalFrameSync, ShutdownFreesTheFramePacingSemaphore)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    auto& metal = static_cast<MetalDevice&>(*device);
    std::atomic<bool> freed{false};
    MetalDeviceTestAccess::ObserveFrameSemaphoreRelease(metal, &freed);
    constexpr uint32_t kFrames = 3;
    for (uint32_t frame = 0; frame < kFrames; ++frame)
    {
        ASSERT_TRUE(device->BeginFrame());
        device->FinalizeFrame();
    }

    device->Shutdown();
    // libdispatch can run a finalizer after the release returns.
    constexpr auto kFinalizerTimeout = std::chrono::seconds(2);
    const auto deadline = std::chrono::steady_clock::now() + kFinalizerTimeout;
    while (!freed.load() && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    EXPECT_TRUE(freed.load()) << "Shutdown kept the frame-pacing semaphore";
}

TEST(MetalDeviceInitialization, ForwardShaderSpecializationDefaultsOnAndHonorsEnvOverride)
{
    {
        const Tests::ScopedEnvVar cleared("GE_METAL_TRY_FORWARD_SPECIALIZATION", nullptr);
        auto device = CreateHeadlessMetalDevice();
        if (!device)
            GTEST_SKIP() << "Metal backend unavailable";
        EXPECT_TRUE(device->GetCapabilities().prefersForwardShaderSpecialization);
        device->Shutdown();
    }
    for (const bool enabled : {false, true})
    {
        SCOPED_TRACE(enabled);
        const Tests::ScopedEnvVar specializationMode("GE_METAL_TRY_FORWARD_SPECIALIZATION", enabled ? "1" : "0");
        auto device = CreateHeadlessMetalDevice();
        if (!device)
            GTEST_SKIP() << "Metal backend unavailable";
        EXPECT_EQ(device->GetCapabilities().prefersForwardShaderSpecialization, enabled);
        device->Shutdown();
    }
}

#if RENDERING_HAS_SHADERC

TEST(MetalSpirvPipeline, TranslatorProducesValidMsl)
{
    static const char* kComp = R"(
#version 450
layout(local_size_x = 16) in;
layout(set = 0, binding = 0, std430) buffer Out { uint values[]; } uOut;
layout(push_constant) uniform Push { uint base; } uPush;
void main() { uOut.values[gl_GlobalInvocationID.x] = uPush.base + gl_GlobalInvocationID.x; }
)";
    std::vector<uint8_t> spv = CompileGlsl(kComp, shaderc_compute_shader, "translate.comp");
    ASSERT_FALSE(spv.empty());

    DescriptorSetLayoutDesc layout{};
    DescriptorBinding storage{};
    storage.binding = 0;
    storage.type = DescriptorType::StorageBuffer;
    storage.shaderStages = kShaderStageCompute;
    layout.bindings.push_back(storage);

    const std::vector<const DescriptorSetLayoutDesc*> layouts{&layout};
    const MetalShaderTranslation translation =
        TranslateSpirvToMsl(spv, MetalShaderStage::Compute, layouts, nullptr);
    ASSERT_TRUE(translation.Success) << "translation error: " << translation.Error;
    EXPECT_EQ(translation.LocalSizeX, 16u);
    EXPECT_NE(translation.Msl.find("main0"), std::string::npos) << translation.Msl;
}

TEST(MetalSpirvPipeline, CombinedDepthFormatBindsWithoutExplicitStencilFormat)
{
    auto device = CreateHeadlessMetalDevice();
    ASSERT_TRUE(device);
    const auto vertex = CompileGlsl(
        "#version 450\nvoid main() { gl_Position = vec4(0.0, 0.0, 0.5, 1.0); }",
        shaderc_vertex_shader, "combined-depth.vert");
    ASSERT_FALSE(vertex.empty());
    PipelineDesc pipelineDesc{};
    pipelineDesc.type = PipelineType::Graphics;
    pipelineDesc.vertexShader = vertex;
    pipelineDesc.depthAttachmentFormat = static_cast<uint32_t>(TextureFormat::D32_SFLOAT_S8_UINT);
    pipelineDesc.depthStencilState.depthTestEnable = true;
    pipelineDesc.depthStencilState.depthWriteEnable = true;
    pipelineDesc.debugName = "CombinedDepthWithoutStencil";
    const auto pipeline = device->CreatePipeline(pipelineDesc);
    ASSERT_TRUE(pipeline.IsValid());
    TextureDesc texture{};
    texture.width = 16;
    texture.height = 16;
    texture.format = pipelineDesc.depthAttachmentFormat;
    texture.usage = static_cast<uint32_t>(TextureUsage::DepthStencil);
    const auto depth = device->CreateTexture(texture);
    ASSERT_TRUE(depth.IsValid());
    auto commands = device->CreateCommandList(IDevice::QueueType::Graphics);
    commands->Begin();
    RenderPassDesc pass{};
    pass.depthTarget = depth;
    commands->BeginRenderPass(pass);
    commands->SetPipeline(pipeline);
    commands->EndRenderPass();
    commands->End();
    device->ExecuteCommandLists({commands.get()});
    device->WaitForIdle();
    device->DestroyPipeline(pipeline);
    device->DestroyTexture(depth);
    device->Shutdown();
}

// Vulkan needs a layout binding only for a resource the stage uses. The translator must fail with a
// message that names the used binding the layout lacks, and must not name the unused one.
TEST(MetalSpirvPipeline, TranslatorNamesAUsedBindingThatTheLayoutLacks)
{
    static const char* kComp = R"(
#version 450
layout(local_size_x = 16) in;
layout(set = 0, binding = 0, std430) buffer Out { uint values[]; } uOut;
layout(set = 0, binding = 3, std430) readonly buffer Unused { uint values[]; } uUnused;
layout(set = 0, binding = 5, std430) readonly buffer Lacking { uint values[]; } uLacking;
void main() { uOut.values[gl_GlobalInvocationID.x] = uLacking.values[gl_GlobalInvocationID.x]; }
)";
    const std::vector<uint8_t> spv = CompileGlsl(kComp, shaderc_compute_shader, "lacking.comp");
    ASSERT_FALSE(spv.empty());

    DescriptorSetLayoutDesc layout{};
    DescriptorBinding storage{};
    storage.binding = 0;
    storage.type = DescriptorType::StorageBuffer;
    storage.shaderStages = kShaderStageCompute;
    layout.bindings.push_back(storage);

    const MetalShaderTranslation translation = TranslateSpirvToMsl(spv, MetalShaderStage::Compute, {&layout}, nullptr);
    ASSERT_FALSE(translation.Success) << translation.Msl;
    EXPECT_NE(translation.Error.find("set 0 binding 5 (uLacking)"), std::string::npos) << translation.Error;
    EXPECT_EQ(translation.Error.find("binding 3"), std::string::npos) << translation.Error;
}

// The whole DescriptorType::AccelerationStructure chain in one pass: SPIR-V
// reflection must classify a descriptor-bound accelerationStructureEXT as its
// own type and never as a UniformBuffer, the Metal
// argument-buffer layout must give it a slot in the shared id space, and the
// translator must emit a real raytracing::acceleration_structure member at
// exactly that [[id(n)]]. A regression in any link renders garbage without any
// API validation error, which is why the whole chain is asserted end to end.
TEST(MetalSpirvPipeline, DescriptorBoundAccelerationStructureTranslates)
{
    static const char* kComp = R"(
#version 460
#extension GL_EXT_ray_query : require
layout(local_size_x = 8) in;
layout(std430, set = 0, binding = 0) buffer Out { vec4 values[]; } uOut;
layout(set = 0, binding = 1) uniform sampler2D uTex;
layout(set = 0, binding = 2) uniform accelerationStructureEXT uTlas;
void main()
{
    rayQueryEXT rq;
    rayQueryInitializeEXT(rq, uTlas, gl_RayFlagsOpaqueEXT, 0xFFu,
                          vec3(0.0), 0.01, vec3(0.0, 0.0, 1.0), 100.0);
    while (rayQueryProceedEXT(rq)) { }
    float t = rayQueryGetIntersectionTypeEXT(rq, true) == gl_RayQueryCommittedIntersectionNoneEXT
                  ? -1.0 : rayQueryGetIntersectionTEXT(rq, true);
    uOut.values[gl_GlobalInvocationID.x] = vec4(textureLod(uTex, vec2(0.5), 0.0).rgb, t);
}
)";
    const std::vector<uint8_t> spv = CompileGlsl(kComp, shaderc_compute_shader, "rayquery.comp");
    ASSERT_FALSE(spv.empty());

#if RENDERING_ENABLE_SPIRV_REFLECTION
    ReflectionOptions opts{};
    StageReflectionResult reflected{};
    std::string reflectError;
    ASSERT_TRUE(ReflectSpirv(ShaderStageKind::Compute,
                             reinterpret_cast<const uint32_t*>(spv.data()), spv.size() / 4, opts,
                             reflected, &reflectError))
        << reflectError;
    const ShaderMeta meta = MergeStages({reflected});
    ASSERT_EQ(meta.Sets.size(), 1u);
    const DescriptorBindingMeta* tlasMeta = nullptr;
    for (const auto& binding : meta.Sets[0].Bindings)
    {
        if (binding.Binding == 2)
            tlasMeta = &binding;
    }
    ASSERT_NE(tlasMeta, nullptr);
    EXPECT_EQ(tlasMeta->Type, ShaderMetaBindingType::kAccelerationStructure);
    EXPECT_EQ(tlasMeta->Name, "uTlas");

    const std::vector<DescriptorSetLayoutDesc> builtLayouts = MaterialBuilder::BuildSetLayouts(meta);
    ASSERT_EQ(builtLayouts.size(), 1u);
    const DescriptorBinding* builtTlas = nullptr;
    for (const auto& binding : builtLayouts[0].bindings)
    {
        if (binding.binding == 2)
            builtTlas = &binding;
    }
    ASSERT_NE(builtTlas, nullptr);
    EXPECT_EQ(builtTlas->type, DescriptorType::AccelerationStructure);
#endif

    DescriptorSetLayoutDesc layout{};
    DescriptorBinding storage{};
    storage.binding = 0;
    storage.type = DescriptorType::StorageBuffer;
    storage.shaderStages = kShaderStageCompute;
    DescriptorBinding sampled{};
    sampled.binding = 1;
    sampled.type = DescriptorType::CombinedImageSampler;
    sampled.shaderStages = kShaderStageCompute;
    DescriptorBinding tlas{};
    tlas.binding = 2;
    tlas.type = DescriptorType::AccelerationStructure;
    tlas.shaderStages = kShaderStageCompute;
    layout.bindings = {storage, sampled, tlas};

    // Slot ids come from one monotonic counter shared by every resource class:
    // b0 buffer -> 0, b1 texture+sampler -> 1,2, b2 acceleration structure -> 3.
    const MetalArgumentBufferLayout slots = ComputeMetalArgumentBufferLayout(layout);
    const MetalArgumentSlot* tlasSlot = slots.FindBinding(2);
    ASSERT_NE(tlasSlot, nullptr);
    EXPECT_EQ(tlasSlot->AccelerationStructureId, 3u);
    EXPECT_EQ(tlasSlot->BufferId, MetalArgumentSlot::kUnused);
    EXPECT_EQ(slots.TotalSlotCount, 4u);

    const std::vector<const DescriptorSetLayoutDesc*> layouts{&layout};
    const MetalShaderTranslation translation =
        TranslateSpirvToMsl(spv, MetalShaderStage::Compute, layouts, nullptr);
    ASSERT_TRUE(translation.Success) << "translation error: " << translation.Error;
    EXPECT_NE(translation.Msl.find("raytracing::acceleration_structure"), std::string::npos)
        << translation.Msl;
    EXPECT_NE(translation.Msl.find("uTlas [[id(3)]]"), std::string::npos) << translation.Msl;
}

TEST(MetalDirectBindings, ReservesTheVertexSizeTableBelowEveryMeshStream)
{
    for (uint32_t slot = 0; slot < VertexBinding::Count; ++slot)
    {
        EXPECT_LT(kMetalDirectVertexBufferSizesIndex, MetalVertexBufferIndex(slot))
            << VertexBindingName(slot);
    }

    DescriptorSetLayoutDesc layout{};
    layout.bindings = {{0, DescriptorType::StorageBuffer, 17, kShaderStageFragment},
                       {50, DescriptorType::StorageBuffer, 2, kShaderStageVertex}};
    const auto direct = ComputeMetalDirectBindings({ComputeMetalArgumentBufferLayout(layout)});
    const auto* fragment = direct.front().FindBinding(0);
    const auto* vertex = direct.front().FindBinding(50);
    ASSERT_NE(fragment, nullptr);
    ASSERT_NE(vertex, nullptr);
    EXPECT_EQ(fragment->DirectVertexBufferId, MetalArgumentSlot::kUnused);
    EXPECT_EQ(vertex->BufferId, 17u);
    EXPECT_EQ(vertex->DirectVertexBufferId, 0u);
    EXPECT_TRUE(MetalDirectVertexBufferFits(*vertex));
    MetalArgumentSlot oversized = *vertex;
    oversized.Count = kMetalDirectVertexBufferSizesIndex + 1;
    EXPECT_FALSE(MetalDirectVertexBufferFits(oversized));
}

static void ExpectTexturedQuadWithDescriptorSet(bool indirect = false, uint32_t indirectCount = 1,
                                               bool sampleTexture = true, bool useJointStream = false,
                                               const char* eventName = "RenderEntities[Metal texture readback]",
                                               bool requireIndirectCommandBuffer = false)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    static const char* kVert = R"(
#version 450
layout(location = 0) out vec2 vUV;
void main()
{
    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    vUV = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";
    static const char* kVertexFromJointSlot = R"(
#version 450
layout(location = 0) in vec2 aPosition;
layout(location = 0) out vec2 vUV;
void main()
{
    vUV = aPosition;
    gl_Position = vec4(aPosition * 2.0 - 1.0, 0.0, 1.0);
}
)";
    static const char* kFrag = R"(
#version 450
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D uTex;
layout(set = 0, binding = 1) uniform Tint { vec4 tint; } uTint;
void main()
{
    outColor = texture(uTex, vUV) * uTint.tint;
}
)";
    const auto vertSpv = CompileGlsl(useJointStream ? kVertexFromJointSlot : kVert,
                                       shaderc_vertex_shader, "quad.vert");
    static constexpr char kFragWithoutTextureRead[] = R"(
#version 450
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 1) uniform Tint { vec4 tint; } uTint;
void main()
{
    outColor = vec4(0.0, uTint.tint.g, 0.0, uTint.tint.a);
}
)";
    const auto fragSpv =
        CompileGlsl(sampleTexture ? kFrag : kFragWithoutTextureRead, shaderc_fragment_shader, "quad.frag");
    ASSERT_FALSE(vertSpv.empty());
    ASSERT_FALSE(fragSpv.empty());

    // A green source: uploaded for direct draws, rendered and copied for counted draws.
    const uint32_t kTexDim = indirect ? 127 : 4;
    TextureDesc texDesc{};
    texDesc.width = kTexDim;
    texDesc.height = kTexDim;
    texDesc.format = static_cast<uint32_t>(indirect ? TextureFormat::R16G16B16A16_FLOAT : TextureFormat::RGBA8_UNORM);
    texDesc.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferDst | TextureUsage::RenderTarget | TextureUsage::TransferSrc);
    TextureHandle texture = device->CreateTexture(texDesc);
    ASSERT_TRUE(texture.IsValid());
    TextureHandle copy = indirect ? device->CreateTexture(texDesc) : texture;
    ASSERT_TRUE(copy.IsValid());

    std::vector<uint8_t> pixels(kTexDim * kTexDim * 4);
    for (uint32_t i = 0; i < kTexDim * kTexDim; ++i)
    {
        pixels[i * 4 + 0] = 0;   // R
        pixels[i * 4 + 1] = 255; // G
        pixels[i * 4 + 2] = 0;   // B
        pixels[i * 4 + 3] = 255; // A
    }
    IDevice::TextureUploadRequest request{};
    request.Texture = texture;
    request.Pixels = pixels.data();
    request.Width = kTexDim;
    request.Height = kTexDim;
    request.RowPitchBytes = kTexDim * 4;
    if (!indirect)
    {
        const IDevice::GpuSyncToken token = device->SubmitTextureUploads(&request, 1);
        ASSERT_TRUE(device->WaitGpuSyncToken(token, 5'000'000'000ull));
    }

    SamplerHandle sampler = device->CreateSampler(SamplerDesc::PointClamp());
    ASSERT_TRUE(sampler.IsValid());

    // Tint UBO: half intensity on green, so the readback proves the UBO and
    // the texture both flowed through the argument buffer.
    const float tint[4] = {1.0f, 0.5f, 1.0f, 1.0f};
    BufferDesc uboDesc{};
    uboDesc.size = sizeof(tint);
    uboDesc.usage = static_cast<uint32_t>(BufferUsage::Uniform);
    BufferHandle ubo = device->CreateBuffer(uboDesc);
    ASSERT_TRUE(ubo.IsValid());
    device->UpdateBuffer(ubo, 0, sizeof(tint), tint);

    // Offscreen render target.
    constexpr uint32_t kRtDim = 64;
    TextureDesc rtDesc{};
    rtDesc.width = kRtDim;
    rtDesc.height = kRtDim;
    rtDesc.format = static_cast<uint32_t>(TextureFormat::BGRA8_UNORM);
    rtDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::TransferSrc);
    TextureHandle rt = device->CreateTexture(rtDesc);
    ASSERT_TRUE(rt.IsValid());

    DescriptorSetLayoutDesc layout{};
    {
        DescriptorBinding tex{};
        tex.binding = 0;
        tex.type = DescriptorType::CombinedImageSampler;
        tex.shaderStages = kShaderStageFragment;
        layout.bindings.push_back(tex);
        DescriptorBinding tintBinding{};
        tintBinding.binding = 1;
        tintBinding.type = DescriptorType::UniformBuffer;
        tintBinding.shaderStages = kShaderStageFragment;
        layout.bindings.push_back(tintBinding);
    }

    PipelineDesc pipelineDesc{};
    pipelineDesc.type = PipelineType::Graphics;
    pipelineDesc.vertexShader = vertSpv;
    pipelineDesc.pixelShader = fragSpv;
    pipelineDesc.descriptorSetLayouts = {layout};
    pipelineDesc.colorAttachmentFormats = {static_cast<uint32_t>(TextureFormat::BGRA8_UNORM)};
    pipelineDesc.rasterizationState.cullMode = CullModeFlagBits::None;
    pipelineDesc.depthStencilState.depthTestEnable = false;
    pipelineDesc.depthStencilState.depthWriteEnable = false;
    pipelineDesc.debugName = "MetalSpirvQuad";
    if (!device->GetCapabilities().supportsBindlessResources)
    {
        const auto vertex = TranslateSpirvToMsl(vertSpv, MetalShaderStage::Vertex, {&layout}, nullptr, false);
        ASSERT_TRUE(vertex.Success) << vertex.Error;
        const auto fragment = TranslateSpirvToMsl(fragSpv, MetalShaderStage::Fragment, {&layout}, nullptr, false);
        ASSERT_TRUE(fragment.Success) << fragment.Error;
    }
    BufferHandle vertexBuffer{};
    if (useJointStream)
    {
        const float positions[] = {0.0f, 0.0f, 2.0f, 0.0f, 0.0f, 2.0f};
        BufferDesc desc{};
        desc.size = sizeof(positions);
        desc.usage = static_cast<uint32_t>(BufferUsage::Vertex);
        vertexBuffer = device->CreateBuffer(desc);
        ASSERT_TRUE(vertexBuffer.IsValid());
        device->UpdateBuffer(vertexBuffer, 0, sizeof(positions), positions);
        pipelineDesc.vertexBindings = {{VertexBinding::Joints, 2 * sizeof(float), 0}};
        pipelineDesc.vertexAttributes = {{0, VertexBinding::Joints, Format::R32G32_FLOAT, 0}};
    }
    if (indirect)
    {
        ColorBlendAttachmentState blend{};
        blend.blendEnable = true;
        blend.dstColorBlendFactor = BlendFactor::One;
        blend.dstAlphaBlendFactor = BlendFactor::One;
        pipelineDesc.colorBlendState.attachments = {blend};
    }
    PipelineHandle pipeline = device->CreatePipeline(pipelineDesc);
    ASSERT_TRUE(pipeline.IsValid());
    if (!sampleTexture)
    {
        const auto* metal = static_cast<MetalDevice&>(*device).GetMetalPipeline(pipeline);
        ASSERT_NE(metal, nullptr);
        EXPECT_TRUE(metal->renderPipeline->supportIndirectCommandBuffers());
    }

    DescriptorSetDesc setDesc{};
    setDesc.layout = layout;
    setDesc.debugName = "MetalSpirvQuadSet";
    DescriptorSetHandle set = device->CreateDescriptorSet(setDesc);
    ASSERT_TRUE(set.IsValid());
    {
        DescriptorSetUpdate update{};
        update.binding = 0;
        update.type = DescriptorType::CombinedImageSampler;
        update.textures = {copy};
        update.samplers = {sampler};
        device->UpdateDescriptorSet(set, update);
    }
    device->UpdateBufferBinding(set, 1, ubo, 0, sizeof(tint));
    BufferDesc readbackDesc{};
    readbackDesc.size = static_cast<size_t>(kRtDim) * kRtDim * 4;
    readbackDesc.usage = static_cast<uint32_t>(BufferUsage::TransferDst);
    BufferHandle readback = device->CreateBuffer(readbackDesc);
    ASSERT_TRUE(readback.IsValid());

    BufferHandle indices{}, records{}, count{};
    if (indirect)
    {
        BufferDesc desc{};
        desc.size = 64;
        desc.usage = static_cast<uint32_t>(BufferUsage::Index | BufferUsage::Storage);
        indices = device->CreateBuffer(desc);
        const uint32_t indexData[] = {0, 1, 2};
        device->UpdateBuffer(indices, 0, sizeof(indexData), indexData);
        desc.usage = static_cast<uint32_t>(BufferUsage::Indirect | BufferUsage::Storage);
        records = device->CreateBuffer(desc);
        count = device->CreateBuffer(desc);
        const uint32_t record[] = {3, 1, 0, 0, 0, 3, 1, 0, 0, 0};
        device->UpdateBuffer(records, 0, sizeof(record), record);
        device->UpdateBuffer(count, 0, sizeof(indirectCount), &indirectCount);
    }
    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    if (indirect)
    {
        RenderPassDesc src{};
        src.colorTargets[0] = texture;
        src.colorTargetCount = 1;
        src.clearColor[0] = true;
        src.clearColorValue[0].r = 0.0f;
        src.clearColorValue[0].g = 1.0f;
        src.clearColorValue[0].b = 0.0f;
        src.clearColorValue[0].a = 1.0f;
        cl->BeginRenderPass(src);
        cl->EndRenderPass();
        cl->Barrier(ResourceBarrier::CreateTextureBarrier(texture, ResourceState::RenderTarget, ResourceState::CopySource));
        cl->CopyTexture(texture, copy);
        cl->Barrier(ResourceBarrier::CreateTextureBarrier(copy, ResourceState::CopyDest, ResourceState::ShaderResource));
    }
    RenderPassDesc pass{};
    pass.colorTargets[0] = rt;
    pass.colorTargetCount = 1;
    pass.clearColor[0] = true;
    pass.clearColorValue[0].r = indirect ? 0.0f : 1.0f; // red clear on direct draws (overdrawn by the quad)
    pass.clearColorValue[0].g = 0.0f;
    pass.clearColorValue[0].b = 0.0f;
    pass.clearColorValue[0].a = 1.0f;
    pass.depthTarget = INVALID_TEXTURE_HANDLE;
    pass.clearDepth = false;
    cl->BeginRenderPass(pass);
    cl->SetPipeline(pipeline);
    if (useJointStream)
    {
        cl->SetVertexBuffer(vertexBuffer, VertexBinding::Joints);
    }
    cl->BindDescriptorSet(0, set, pipeline);
    cl->SetViewport(0.0f, 0.0f, static_cast<float>(kRtDim), static_cast<float>(kRtDim));
    cl->SetScissor(0, 0, kRtDim, kRtDim);
    if (indirect)
    {
        cl->SetIndexBuffer(indices, IndexType::Uint32);
        cl->BeginEvent(eventName);
        cl->DrawIndexedIndirectCount(records, count, 2, 20, 0, 0);
        cl->EndEvent();
    }
    else
    {
        cl->Draw(3);
    }
    cl->EndRenderPass();
    cl->Barrier(ResourceBarrier::CreateTextureBarrier(rt, ResourceState::RenderTarget, ResourceState::CopySource));
    cl->CopyTextureToBuffer(rt, readback, kRtDim, kRtDim);
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->WaitForIdle();

    const uint8_t* mapped = static_cast<const uint8_t*>(device->MapBuffer(readback));
    ASSERT_NE(mapped, nullptr);
    // Center pixel, BGRA: green 255 * tint 0.5 = ~128.
    const uint8_t* center = mapped + ((kRtDim / 2) * kRtDim + kRtDim / 2) * 4;
    EXPECT_EQ(center[0], 0u) << "B";
    EXPECT_NEAR(center[1], indirect ? std::min(indirectCount, 2u) * 127.5f : 127.5f, 2)
        << "G (counted quad tint)";
    EXPECT_EQ(center[2], 0u) << "R";
    EXPECT_EQ(center[3], 255u) << "A";
#if GE_DEBUG_INSTRUMENTATION
    if (requireIndirectCommandBuffer)
    {
        const auto* metal = static_cast<MetalDevice&>(*device).GetMetalPipeline(pipeline);
        if (metal != nullptr && !metal->UsesPaddedCountedDraws)
        {
            EXPECT_EQ(MetalCommandListTestAccess::IndirectCountDirectDrawCallCount(*cl), 0u)
                << "textured pass '" << eventName << "' should use an indirect command buffer, not direct draws";
            EXPECT_GT(MetalCommandListTestAccess::IndirectCountTranslationCount(*cl), 0u);
        }
    }
#endif

    if (indirect)
    {
        device->DestroyBuffer(indices);
        device->DestroyBuffer(records);
        device->DestroyBuffer(count);
    }
    if (vertexBuffer.IsValid())
    {
        device->DestroyBuffer(vertexBuffer);
    }
    device->DestroyBuffer(readback);
    device->DestroyBuffer(ubo);
    device->DestroyDescriptorSet(set);
    device->DestroySampler(sampler);
    device->DestroyTexture(rt);
    if (indirect)
    {
        device->DestroyTexture(copy);
    }
    device->DestroyTexture(texture);
    device->Shutdown();
}

TEST(MetalSpirvPipeline, TexturedQuadWithDescriptorSet)
{
    ExpectTexturedQuadWithDescriptorSet();
}

TEST(MetalSpirvPipeline, IndirectCountSamplesCopiedHdrTextureAndHonorsCount)
{
    for (uint32_t count : {0u, 1u, 2u, 3u})
    {
        SCOPED_TRACE(count);
        ExpectTexturedQuadWithDescriptorSet(true, count);
    }
}

TEST(MetalSpirvPipeline, IndirectCountRendersWithAnUnusedFragmentTextureSlot)
{
    ExpectTexturedQuadWithDescriptorSet(true, 0, false);
    ExpectTexturedQuadWithDescriptorSet(true, 1, false);
}

// Textured pipelines that compiled with indirect-command-buffer support must use the ICB
// translation path even outside RenderEntities[...] passes (e.g. DepthPrepass / Shadow Cascades).
TEST(MetalSpirvPipeline, IndirectCountTexturedDepthPassUsesIndirectCommandBuffer)
{
    ExpectTexturedQuadWithDescriptorSet(true, 2, true, false, "DepthPrepass[Test]", true);
}

namespace
{
// Whether Metal built the pipeline for indirect command buffers.
bool PipelineSupportsIndirectCommandBuffers(IDevice& device, bool readsImage,
                                           std::optional<DescriptorType> imageBinding)
{
    static const char* kVert = R"(
#version 450
void main()
{
    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";
    static const char* kPlainFrag = R"(
#version 450
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 1) uniform Tint { vec4 tint; } uTint;
void main() { outColor = uTint.tint; }
)";
    static const char* kTexturedFrag = R"(
#version 450
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D uTex;
layout(set = 0, binding = 1) uniform Tint { vec4 tint; } uTint;
void main() { outColor = texture(uTex, gl_FragCoord.xy) * uTint.tint; }
)";
    static const char* kStorageFrag = R"(
#version 450
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0, rgba8) readonly uniform image2D uImage;
layout(set = 0, binding = 1) uniform Tint { vec4 tint; } uTint;
void main() { outColor = imageLoad(uImage, ivec2(gl_FragCoord.xy)) * uTint.tint; }
)";
    const char* fragment = kPlainFrag;
    if (readsImage)
        fragment = imageBinding == DescriptorType::StorageImage ? kStorageFrag : kTexturedFrag;
    DescriptorSetLayoutDesc layout{};
    if (imageBinding)
        layout.bindings.push_back({0, *imageBinding, 1, kShaderStageFragment});
    layout.bindings.push_back({1, DescriptorType::UniformBuffer, 1, kShaderStageFragment});
    PipelineDesc desc{};
    desc.type = PipelineType::Graphics;
    desc.vertexShader = CompileGlsl(kVert, shaderc_vertex_shader, "icb.vert");
    desc.pixelShader = CompileGlsl(fragment, shaderc_fragment_shader, "icb.frag");
    desc.descriptorSetLayouts = {layout};
    desc.colorAttachmentFormats = {static_cast<uint32_t>(TextureFormat::BGRA8_UNORM)};
    desc.depthStencilState.depthTestEnable = false;
    desc.debugName = "MetalIcbSupport";
    const PipelineHandle pipeline = device.CreatePipeline(desc);
    EXPECT_TRUE(pipeline.IsValid());
    const MetalPipeline* metal = static_cast<MetalDevice&>(device).GetMetalPipeline(pipeline);
    const bool supports = metal != nullptr && metal->renderPipeline != nullptr &&
                          metal->renderPipeline->supportIndirectCommandBuffers();
    device.DestroyPipeline(pipeline);
    return supports;
}
} // namespace

TEST(MetalSpirvPipeline, TexturedForwardPipelineSupportsCountedDrawsOnAppleGpus)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
        GTEST_SKIP() << "Metal backend unavailable";
    const auto& caps = device->GetCapabilities();
    const bool supportsIndirectCommands = caps.supportsDrawIndirectCountNative && caps.supportsBindlessResources;
    const bool appleGpu = static_cast<MetalDevice&>(*device).GetMTLDevice()->supportsFamily(MTL::GPUFamilyApple7);
    const bool sampledIndirect = GameEngine::Platform::EnvironmentSwitchEnabled("GE_METAL_TRY_TEXTURED_ICB", appleGpu);
    const bool storageIndirect = GameEngine::Platform::EnvironmentSwitchEnabled("GE_METAL_TRY_TEXTURED_ICB", false);
    EXPECT_EQ(PipelineSupportsIndirectCommandBuffers(*device, true, DescriptorType::CombinedImageSampler),
              supportsIndirectCommands && sampledIndirect);
    EXPECT_EQ(PipelineSupportsIndirectCommandBuffers(*device, false, std::nullopt), supportsIndirectCommands);
    EXPECT_EQ(PipelineSupportsIndirectCommandBuffers(*device, false, DescriptorType::CombinedImageSampler),
              supportsIndirectCommands);
    EXPECT_EQ(PipelineSupportsIndirectCommandBuffers(*device, true, DescriptorType::StorageImage),
              supportsIndirectCommands && storageIndirect);
    EXPECT_EQ(PipelineSupportsIndirectCommandBuffers(*device, false, DescriptorType::StorageImage),
              supportsIndirectCommands);
    device->Shutdown();
}

namespace
{
// The MSL dumps of failed compiles that carry this pipeline name.
std::vector<std::filesystem::path> FailedMslDumps(const std::string& pipelineName)
{
    std::vector<std::filesystem::path> dumps;
    std::error_code error;
    const std::string prefix = "ge_msl_fail_" + pipelineName + "_";
    for (const auto& entry : std::filesystem::directory_iterator("/tmp", error))
        if (entry.path().filename().string().starts_with(prefix))
            dumps.push_back(entry.path());
    return dumps;
}
} // namespace

// Two variants of one pipeline that fail to compile leave two dumps: the file name carries the hash of
// the source, so the second variant does not overwrite the first.
TEST(MetalSpirvPipeline, EachFailedVariantOfAPipelineDumpsItsOwnMsl)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
        GTEST_SKIP() << "Metal backend unavailable";
    const std::string name = "MslDumpVariantProbe";
    for (const auto& dump : FailedMslDumps(name))
        std::filesystem::remove(dump);
    for (const char* source : {"not msl: variant a", "not msl: variant b"})
    {
        PipelineDesc desc{};
        desc.type = PipelineType::Graphics;
        desc.vertexShader.assign(source, source + std::strlen(source));
        desc.colorAttachmentFormats = {static_cast<uint32_t>(TextureFormat::BGRA8_UNORM)};
        desc.debugName = name.c_str();
        EXPECT_FALSE(device->CreatePipeline(desc).IsValid());
    }
    const auto dumps = FailedMslDumps(name);
    EXPECT_EQ(dumps.size(), 2u);
    for (const auto& dump : dumps)
        std::filesystem::remove(dump);
    device->Shutdown();
}

TEST(MetalSpirvPipeline, CompatibilityDirectBindingsPreserveTheJointStream)
{
    ScopedMetalCompatibility compatibility;
    Logger::Log::Initialize({});
    ExpectTexturedQuadWithDescriptorSet(false, 1, /*sampleTexture=*/true, /*useJointStream=*/true);
    Logger::Log::Shutdown();
}

namespace
{
// A BC texture samples as the colors its blocks encode. The first and the last
// block of each level of the chain the readback tests upload are drawn through
// texelFetch and read back as texels, so the upload is checked through the
// sampler's BC decode, not only through a copy that a matching readback bug
// could cancel out.
void ExpectBcMipChainSamplesAsItsEncodedColors(TextureFormat format)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    if (!GpuSamplesBlockCompression(*device))
    {
        device->Shutdown();
        GTEST_SKIP() << "This GPU does not sample BC";
    }

    static const char* kVert = R"(
#version 450
void main()
{
    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";
    static const char* kFrag = R"(
#version 450
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D uTex;
// x: the mip level; y, z: the level's bottom-right texel.
layout(set = 0, binding = 1) uniform Level { ivec4 level; } uLevel;
void main()
{
    // The left half of the 4x4 target fetches the level's first texel, the
    // right half its last.
    ivec2 texel = gl_FragCoord.x < 2.0 ? ivec2(0, 0) : uLevel.level.yz;
    outColor = texelFetch(uTex, texel, uLevel.level.x);
}
)";
    const std::vector<uint8_t> vertSpv = CompileGlsl(kVert, shaderc_vertex_shader, "bc.vert");
    const std::vector<uint8_t> fragSpv = CompileGlsl(kFrag, shaderc_fragment_shader, "bc.frag");
    ASSERT_FALSE(vertSpv.empty());
    ASSERT_FALSE(fragSpv.empty());

    constexpr uint32_t kWidth = 20;
    constexpr uint32_t kHeight = 12;
    constexpr uint32_t kMipLevels = 5; // 20x12, 10x6, 5x3, 2x1, 1x1
    TextureDesc texDesc{};
    texDesc.width = kWidth;
    texDesc.height = kHeight;
    texDesc.mipLevels = kMipLevels;
    texDesc.format = static_cast<uint32_t>(format);
    texDesc.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
    TextureHandle texture = device->CreateTexture(texDesc);
    ASSERT_TRUE(texture.IsValid());
    const BcMipChain chain = UploadDistinctBcMipChain(*device, texture, format, kWidth, kHeight, kMipLevels);
    SamplerHandle sampler = device->CreateSampler(SamplerDesc::PointClamp());
    ASSERT_TRUE(sampler.IsValid());

    // std140 rounds the block to 16 bytes.
    constexpr size_t kLevelBlockBytes = 16;
    BufferDesc uboDesc{};
    uboDesc.size = kLevelBlockBytes;
    uboDesc.usage = static_cast<uint32_t>(BufferUsage::Uniform);
    BufferHandle ubo = device->CreateBuffer(uboDesc);
    ASSERT_TRUE(ubo.IsValid());

    constexpr uint32_t kRtDim = 4;
    TextureDesc rtDesc{};
    rtDesc.width = kRtDim;
    rtDesc.height = kRtDim;
    rtDesc.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    rtDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::TransferSrc);
    TextureHandle rt = device->CreateTexture(rtDesc);
    ASSERT_TRUE(rt.IsValid());

    DescriptorSetLayoutDesc layout{};
    {
        DescriptorBinding tex{};
        tex.binding = 0;
        tex.type = DescriptorType::CombinedImageSampler;
        tex.shaderStages = kShaderStageFragment;
        layout.bindings.push_back(tex);
        DescriptorBinding level{};
        level.binding = 1;
        level.type = DescriptorType::UniformBuffer;
        level.shaderStages = kShaderStageFragment;
        layout.bindings.push_back(level);
    }
    PipelineDesc pipelineDesc{};
    pipelineDesc.type = PipelineType::Graphics;
    pipelineDesc.vertexShader = vertSpv;
    pipelineDesc.pixelShader = fragSpv;
    pipelineDesc.descriptorSetLayouts = {layout};
    pipelineDesc.colorAttachmentFormats = {static_cast<uint32_t>(TextureFormat::RGBA8_UNORM)};
    pipelineDesc.rasterizationState.cullMode = CullModeFlagBits::None;
    pipelineDesc.depthStencilState.depthTestEnable = false;
    pipelineDesc.depthStencilState.depthWriteEnable = false;
    pipelineDesc.debugName = "MetalBcTexelFetch";
    PipelineHandle pipeline = device->CreatePipeline(pipelineDesc);
    ASSERT_TRUE(pipeline.IsValid());

    DescriptorSetDesc setDesc{};
    setDesc.layout = layout;
    setDesc.debugName = "MetalBcTexelFetchSet";
    DescriptorSetHandle set = device->CreateDescriptorSet(setDesc);
    ASSERT_TRUE(set.IsValid());
    DescriptorSetUpdate update{};
    update.binding = 0;
    update.type = DescriptorType::CombinedImageSampler;
    update.textures = {texture};
    update.samplers = {sampler};
    device->UpdateDescriptorSet(set, update);
    device->UpdateBufferBinding(set, 1, ubo, 0, kLevelBlockBytes);

    BufferDesc readbackDesc{};
    readbackDesc.size = static_cast<size_t>(kRtDim) * kRtDim * 4;
    readbackDesc.usage = static_cast<uint32_t>(BufferUsage::TransferDst);
    BufferHandle readback = device->CreateBuffer(readbackDesc);
    ASSERT_TRUE(readback.IsValid());

    for (uint32_t mip = 0; mip < kMipLevels; ++mip)
    {
        const int32_t lastX = static_cast<int32_t>(std::max(1u, kWidth >> mip)) - 1;
        const int32_t lastY = static_cast<int32_t>(std::max(1u, kHeight >> mip)) - 1;
        const std::array<int32_t, 4> level{static_cast<int32_t>(mip), lastX, lastY, 0};
        device->UpdateBuffer(ubo, 0, sizeof(level), level.data());

        auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
        cl->Begin();
        RenderPassDesc pass{};
        pass.colorTargets[0] = rt;
        pass.colorTargetCount = 1;
        pass.clearColor[0] = true;
        pass.depthTarget = INVALID_TEXTURE_HANDLE;
        pass.clearDepth = false;
        cl->BeginRenderPass(pass);
        cl->SetPipeline(pipeline);
        cl->BindDescriptorSet(0, set, pipeline);
        cl->SetViewport(0.0f, 0.0f, static_cast<float>(kRtDim), static_cast<float>(kRtDim));
        cl->SetScissor(0, 0, kRtDim, kRtDim);
        cl->Draw(3);
        cl->EndRenderPass();
        cl->Barrier(ResourceBarrier::CreateTextureBarrier(rt, ResourceState::RenderTarget, ResourceState::CopySource));
        cl->CopyTextureToBuffer(rt, readback, kRtDim, kRtDim);
        cl->End();
        device->ExecuteCommandLists({cl.get()});
        device->WaitForIdle();

        const uint8_t* mapped = static_cast<const uint8_t*>(device->MapBuffer(readback));
        ASSERT_NE(mapped, nullptr);
        // BC7 mode 6 and BC4 store the endpoint exactly and index 0 weights it
        // fully, so the decoded texel equals the encoded color bit for bit.
        const std::array<uint8_t, 4> expectedFirst = BcShadeColor(format, chain.FirstBlockShades[mip]);
        const std::array<uint8_t, 4> expectedLast = BcShadeColor(format, chain.LastBlockShades[mip]);
        const uint8_t* row = mapped + static_cast<size_t>(kRtDim / 2) * kRtDim * 4;
        const uint8_t* first = row;
        const uint8_t* last = row + static_cast<size_t>(kRtDim - 1) * 4;
        for (size_t channel = 0; channel < expectedFirst.size(); ++channel)
        {
            EXPECT_EQ(first[channel], expectedFirst[channel]) << "mip " << mip << ", first block, channel " << channel;
            EXPECT_EQ(last[channel], expectedLast[channel]) << "mip " << mip << ", last block, channel " << channel;
        }
        device->UnmapBuffer(readback);
    }

    device->DestroyBuffer(readback);
    device->DestroyBuffer(ubo);
    device->DestroyDescriptorSet(set);
    device->DestroyPipeline(pipeline);
    device->DestroySampler(sampler);
    device->DestroyTexture(rt);
    device->DestroyTexture(texture);
    device->Shutdown();
}
} // namespace

// BC7: 16-byte blocks, mode 6.
TEST(MetalSpirvPipeline, Bc7TextureSamplesAsItsEncodedColors)
{
    ExpectBcMipChainSamplesAsItsEncodedColors(TextureFormat::BC7_UNORM);
}

// BC4: 8-byte blocks, sampled as (red, 0, 0, 1).
TEST(MetalSpirvPipeline, Bc4TextureSamplesAsItsEncodedColors)
{
    ExpectBcMipChainSamplesAsItsEncodedColors(TextureFormat::BC4_UNORM);
}

TEST(MetalDeviceCapabilities, DepthOwnerReplayRequiresNativeResources)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
        GTEST_SKIP() << "Metal backend unavailable";

    auto* nativeDevice = static_cast<MetalDevice&>(*device).GetMTLDevice();
    const auto& capabilities = device->GetCapabilities();
    const bool indexedReplayAvailable =
        nativeDevice->argumentBuffersSupport() >= MTL::ArgumentBuffersTier2 &&
        nativeDevice->supportsFamily(MTL::GPUFamilyApple7) &&
        capabilities.supportsBufferDeviceAddress && capabilities.supportsShaderInt64 &&
        capabilities.supportsDrawIndirectCountNative;
    constexpr NS::UInteger kMeshReplayBufferBytes = 64u * 1024u * 1024u;
    const bool meshReplayAvailable = indexedReplayAvailable && capabilities.supportsIndirectMeshTasks &&
        nativeDevice->maxBufferLength() >= kMeshReplayBufferBytes;

    EXPECT_EQ(capabilities.supportsIndexedDepthOwnerReplay, indexedReplayAvailable);
    EXPECT_EQ(capabilities.supportsIndexedDepthMeshReplay, meshReplayAvailable);
}

namespace
{
enum class MeshTriangleInput { None, Mesh, Object };
enum class MeshTriangleDraw { Direct, Indirect, Empty };

void ExpectMeshTriangle(MeshTriangleInput input)
{
    const bool withInputs = input != MeshTriangleInput::None;
    const bool withMeshInputs = input == MeshTriangleInput::Mesh;
    const bool withObject = input == MeshTriangleInput::Object;
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    if (!device->GetCapabilities().supportsMeshShaders)
    {
        GTEST_SKIP() << "mesh shaders unsupported on this GPU";
    }
    if (withInputs && (!device->GetCapabilities().supportsBufferDeviceAddress ||
                       !device->GetCapabilities().supportsBindlessResources))
    {
        GTEST_SKIP() << "mesh input test requires device addresses and argument buffers";
    }

    static const char* kMesh = R"(
#extension GL_EXT_mesh_shader : require
#ifdef MESH_INPUTS
#extension GL_EXT_buffer_reference : require
#endif
layout(local_size_x = 1) in;
layout(triangles) out;
layout(max_vertices = 3, max_primitives = 1) out;
#ifdef MESH_INPUTS
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer MeshPosition { float OffsetX; };
layout(push_constant) uniform MeshPlacement { MeshPosition Position; } placement;
layout(set = 0, binding = 0, std140) uniform MeshVerticalOffset { float OffsetY; } vertical;
#endif
#ifdef OBJECT_INPUTS
taskPayloadSharedEXT struct MeshPlacementPayload { float OffsetX; } payload;
#endif
void main()
{
    SetMeshOutputsEXT(3, 1);
#ifdef MESH_INPUTS
    vec2 offset = vec2(placement.Position.OffsetX, vertical.OffsetY);
#elif defined(OBJECT_INPUTS)
    vec2 offset = vec2(payload.OffsetX, 0.75);
#else
    vec2 offset = vec2(0.75);
#endif
    gl_MeshVerticesEXT[0].gl_Position = vec4(vec2(-1.35, -1.35) + offset, 0.0, 1.0);
    gl_MeshVerticesEXT[1].gl_Position = vec4(vec2(-0.15, -1.35) + offset, 0.0, 1.0);
    gl_MeshVerticesEXT[2].gl_Position = vec4(vec2(-0.75, -0.15) + offset, 0.0, 1.0);
    gl_PrimitiveTriangleIndicesEXT[0] = uvec3(0, 1, 2);
}
)";
    static const char* kFrag = R"(
#version 450
layout(location = 0) out vec4 outColor;
void main() { outColor = vec4(0.0, 1.0, 0.0, 1.0); }
)";
    static const char* kObject = R"(
#version 460
#extension GL_EXT_mesh_shader : require
#extension GL_EXT_buffer_reference : require
layout(local_size_x = 1) in;
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer MeshPosition { float OffsetX; };
layout(push_constant) uniform MeshPlacement { MeshPosition Position; } placement;
taskPayloadSharedEXT struct MeshPlacementPayload { float OffsetX; } payload;
void main()
{
    payload.OffsetX = placement.Position.OffsetX;
    EmitMeshTasksEXT(1, 1, 1);
}
)";
    std::string meshSource = "#version 460\n";
    if (withMeshInputs)
        meshSource += "#define MESH_INPUTS\n";
    if (withObject)
        meshSource += "#define OBJECT_INPUTS\n";
    meshSource += kMesh;
    std::vector<uint8_t> meshSpv = CompileGlsl(meshSource.c_str(), shaderc_mesh_shader, "tri.mesh");
    std::vector<uint8_t> fragSpv = CompileGlsl(kFrag, shaderc_fragment_shader, "tri.frag");
    ASSERT_FALSE(meshSpv.empty());
    ASSERT_FALSE(fragSpv.empty());
    std::vector<uint8_t> objectSpv;
    if (withObject)
    {
        objectSpv = CompileGlsl(kObject, shaderc_task_shader, "tri.task");
        ASSERT_FALSE(objectSpv.empty());
    }

    constexpr uint32_t kRtDim = 64;
    TextureDesc rtDesc{};
    rtDesc.width = kRtDim;
    rtDesc.height = kRtDim;
    rtDesc.format = static_cast<uint32_t>(TextureFormat::BGRA8_UNORM);
    rtDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::TransferSrc);
    TextureHandle rt = device->CreateTexture(rtDesc);
    ASSERT_TRUE(rt.IsValid());

    BufferHandle position{};
    BufferHandle vertical{};
    DescriptorSetHandle inputs{};
    DescriptorSetLayoutDesc layout{};
    uint64_t positionAddress = 0;
    if (withInputs)
    {
        constexpr float kOffsetX = 0.75f;
        BufferDesc addressDesc{};
        addressDesc.size = sizeof(kOffsetX);
        addressDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::ShaderDeviceAddress);
        position = device->CreateBuffer(addressDesc);
        ASSERT_TRUE(position.IsValid());
        device->UpdateBuffer(position, 0, sizeof(kOffsetX), &kOffsetX);
        positionAddress = device->GetBufferDeviceAddress(position);
        ASSERT_NE(positionAddress, 0u);
    }
    if (withMeshInputs)
    {
        const GameEngine::Mathematics::Vector4 offsetY{0.75f, 0.0f, 0.0f, 0.0f};
        BufferDesc verticalDesc{};
        verticalDesc.size = sizeof(offsetY);
        verticalDesc.usage = static_cast<uint32_t>(BufferUsage::Uniform);
        vertical = device->CreateBuffer(verticalDesc);
        ASSERT_TRUE(vertical.IsValid());
        device->UpdateBuffer(vertical, 0, sizeof(offsetY), &offsetY);
        layout.bindings.push_back({0, DescriptorType::UniformBuffer, 1, kShaderStageMesh});
        DescriptorSetDesc descriptorSet{};
        descriptorSet.layout = layout;
        inputs = device->CreateDescriptorSet(descriptorSet);
        ASSERT_TRUE(inputs.IsValid());
        device->UpdateBufferBinding(inputs, 0, vertical, 0, sizeof(offsetY));
    }

    PipelineDesc pipelineDesc{};
    pipelineDesc.type = PipelineType::Mesh;
    pipelineDesc.meshShader = meshSpv;
    pipelineDesc.amplificationShader = objectSpv;
    pipelineDesc.pixelShader = fragSpv;
    pipelineDesc.colorAttachmentFormats = {static_cast<uint32_t>(TextureFormat::BGRA8_UNORM)};
    pipelineDesc.rasterizationState.cullMode = CullModeFlagBits::None;
    pipelineDesc.depthStencilState.depthTestEnable = false;
    pipelineDesc.depthStencilState.depthWriteEnable = false;
    if (withMeshInputs)
        pipelineDesc.descriptorSetLayouts = {layout};
    if (withInputs)
    {
        constexpr uint32_t kShaderStageTask = 0x00000040u; // VK_SHADER_STAGE_TASK_BIT_EXT
        pipelineDesc.pushConstantSize = sizeof(positionAddress);
        pipelineDesc.pushConstantStagesMask = withObject ? kShaderStageTask : kShaderStageMesh;
    }
    pipelineDesc.debugName = "MetalMeshTriangle";
    PipelineHandle pipeline = device->CreatePipeline(pipelineDesc);
    ASSERT_TRUE(pipeline.IsValid());

    BufferDesc readbackDesc{};
    readbackDesc.size = static_cast<size_t>(kRtDim) * kRtDim * 4;
    readbackDesc.usage = static_cast<uint32_t>(BufferUsage::TransferDst);
    BufferHandle readback = device->CreateBuffer(readbackDesc);
    ASSERT_TRUE(readback.IsValid());

    constexpr size_t kArgumentOffset = sizeof(uint32_t);
    constexpr size_t kGridBytes = 3u * sizeof(uint32_t);
    constexpr size_t kPlacementOffset = kArgumentOffset + kGridBytes;
    BufferDesc argumentDesc{};
    argumentDesc.size = kPlacementOffset;
    argumentDesc.usage = static_cast<uint32_t>(BufferUsage::Indirect | BufferUsage::TransferDst);
    PipelineHandle gridWriter{};
    uint64_t gridAddress = 0;
    if (withObject)
    {
        argumentDesc.size += sizeof(float);
        argumentDesc.usage |= static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::ShaderDeviceAddress);
    }
    const BufferHandle arguments = device->CreateBuffer(argumentDesc);
    ASSERT_TRUE(arguments.IsValid());

    struct GridWriterConstants
    {
        uint64_t Address;
        uint32_t GroupsX;
        uint32_t Reserved = 0;
    };
    if (withObject)
    {
        static const char* kWriteGrid = R"(
#version 450
#extension GL_EXT_buffer_reference : require
layout(local_size_x = 1) in;
layout(buffer_reference, std430, buffer_reference_align = 4) writeonly buffer Grid
{
    uint x;
    uint y;
    uint z;
    float offsetX;
};
layout(push_constant) uniform GridWriter
{
    Grid grid;
    uint groupsX;
} constants;
void main()
{
    constants.grid.x = constants.groupsX;
    constants.grid.y = 1;
    constants.grid.z = 1;
    constants.grid.offsetX = 0.75;
}
)";
        PipelineDesc computeDesc{};
        computeDesc.type = PipelineType::Compute;
        computeDesc.computeShader = CompileGlsl(kWriteGrid, shaderc_compute_shader, "write-object-grid.comp");
        ASSERT_FALSE(computeDesc.computeShader.empty());
        computeDesc.pushConstantSize = sizeof(GridWriterConstants);
        computeDesc.pushConstantStagesMask = kShaderStageCompute;
        computeDesc.debugName = "WriteMetalObjectGrid";
        gridWriter = device->CreatePipeline(computeDesc);
        ASSERT_TRUE(gridWriter.IsValid());
        const uint64_t argumentAddress = device->GetBufferDeviceAddress(arguments);
        ASSERT_NE(argumentAddress, 0u);
        gridAddress = argumentAddress + kArgumentOffset;
    }

    constexpr std::array kDrawModes{MeshTriangleDraw::Direct, MeshTriangleDraw::Indirect, MeshTriangleDraw::Empty};
    for (const MeshTriangleDraw mode : std::span{kDrawModes}.first(withObject ? 3u : 2u))
    {
        const bool indirect = mode != MeshTriangleDraw::Direct;
        const bool empty = mode == MeshTriangleDraw::Empty;
        SCOPED_TRACE(empty ? "empty indirect object grid" : indirect ? "indirect grid" : "direct grid");
        auto commandList = device->CreateCommandList(IDevice::QueueType::Graphics);
        commandList->Begin();
        if (indirect)
        {
            EXPECT_TRUE(device->GetCapabilities().supportsIndirectMeshTasks);
            commandList->FillBuffer(arguments, 0, kArgumentOffset, 0u);
            commandList->FillBuffer(arguments, kArgumentOffset, kGridBytes, withObject && !empty ? 0u : 1u);
            if (withObject)
            {
                // Seed the opposite grid size and placement before the compute pass.
                const uint32_t initialPlacement = std::bit_cast<uint32_t>(empty ? 0.75f : 0.0f);
                commandList->FillBuffer(arguments, kPlacementOffset, sizeof(float), initialPlacement);
                commandList->Barrier(ResourceBarrier::CreateBufferBarrier(arguments, ResourceState::CopyDest,
                                                                          ResourceState::UnorderedAccess));
                const GridWriterConstants constants{gridAddress, empty ? 0u : 1u};
                commandList->SetPipeline(gridWriter);
                commandList->SetConstants(0, sizeof(constants), &constants);
                commandList->Dispatch(1, 1, 1);
                commandList->Barrier(ResourceBarrier::CreateBufferBarrier(
                    arguments, ResourceState::UnorderedAccess, ResourceState::IndirectArgs));
            }
            else
            {
                commandList->Barrier(
                    ResourceBarrier::CreateBufferBarrier(arguments, ResourceState::CopyDest, ResourceState::IndirectArgs));
            }
        }
        RenderPassDesc pass{};
        pass.colorTargets[0] = rt;
        pass.colorTargetCount = 1;
        pass.clearColor[0] = true;
        pass.clearColorValue[0].r = 1.0f; // red clear — the green triangle must overdraw it
        pass.clearColorValue[0].g = 0.0f;
        pass.clearColorValue[0].b = 0.0f;
        pass.clearColorValue[0].a = 1.0f;
        pass.depthTarget = INVALID_TEXTURE_HANDLE;
        pass.clearDepth = false;
        commandList->BeginRenderPass(pass);
        if (withInputs)
        {
            const uint64_t address = indirect && withObject ? gridAddress + kGridBytes : positionAddress;
            commandList->SetConstants(0, sizeof(address), &address);
        }
        commandList->SetPipeline(pipeline);
        if (withMeshInputs)
            commandList->BindDescriptorSet(0, inputs, pipeline);
        commandList->SetViewport(0.0f, 0.0f, static_cast<float>(kRtDim), static_cast<float>(kRtDim));
        commandList->SetScissor(0, 0, kRtDim, kRtDim);
        if (indirect)
            commandList->DrawMeshTasksIndirect(arguments, kArgumentOffset);
        else
            commandList->DrawMeshTasks(1);
        commandList->EndRenderPass();
        commandList->Barrier(ResourceBarrier::CreateTextureBarrier(rt, ResourceState::RenderTarget, ResourceState::CopySource));
        commandList->CopyTextureToBuffer(rt, readback, kRtDim, kRtDim);
        commandList->End();
        device->ExecuteCommandLists({commandList.get()});
        device->WaitForIdle();

        const uint8_t* mapped = static_cast<const uint8_t*>(device->MapBuffer(readback));
        ASSERT_NE(mapped, nullptr);
        // Center pixel (NDC 0,0) lies inside the triangle. BGRA: green fill.
        const uint8_t* center = mapped + ((kRtDim / 2) * kRtDim + kRtDim / 2) * 4;
        EXPECT_EQ(center[0], 0u) << "B";
        EXPECT_EQ(center[1], empty ? 0u : 255u) << "G (mesh-shader triangle fill)";
        EXPECT_EQ(center[2], empty ? 255u : 0u) << "R (clear color)";
        EXPECT_EQ(center[3], 255u) << "A";
        device->UnmapBuffer(readback);
    }

    if (withMeshInputs)
    {
        device->DestroyDescriptorSet(inputs);
        device->DestroyBuffer(vertical);
    }
    if (withInputs)
        device->DestroyBuffer(position);
    if (gridWriter.IsValid())
        device->DestroyPipeline(gridWriter);
    device->DestroyBuffer(arguments);
    device->DestroyBuffer(readback);
    device->DestroyTexture(rt);
    device->Shutdown();
}
} // namespace

TEST(MetalSpirvPipeline, MeshShaderTriangle)
{
    ExpectMeshTriangle(MeshTriangleInput::None);
}

TEST(MetalSpirvPipeline, MeshShaderReadsPushConstantsAndDescriptors)
{
    ExpectMeshTriangle(MeshTriangleInput::Mesh);
}

TEST(MetalSpirvPipeline, ObjectShaderReadsDeviceAddressFromPushConstants)
{
    ExpectMeshTriangle(MeshTriangleInput::Object);
}

TEST(MetalSpirvPipeline, MultiThreadObjectShaderCompactsAndEmitsMeshTasks)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
        GTEST_SKIP() << "Metal backend unavailable";
    if (!device->GetCapabilities().supportsMeshShaders)
        GTEST_SKIP() << "mesh shaders unsupported on this GPU";

    static const char* kTask = R"(
#version 460
#extension GL_EXT_mesh_shader : require
#extension GL_KHR_shader_subgroup_basic : require
#extension GL_KHR_shader_subgroup_ballot : require
layout(local_size_x = 32) in;
struct Payload { uint slots[32]; };
taskPayloadSharedEXT Payload payload;
shared uint sCount;
void main()
{
    if (gl_LocalInvocationIndex == 0u)
        sCount = 0u;
    barrier();
    bool keep = (gl_LocalInvocationIndex == 5u) || (gl_LocalInvocationIndex == 19u);
    uvec4 ballot = subgroupBallot(keep);
    uint waveCount = subgroupBallotBitCount(ballot);
    uint waveBase = 0u;
    if (subgroupElect() && waveCount > 0u)
        waveBase = atomicAdd(sCount, waveCount);
    waveBase = subgroupBroadcastFirst(waveBase);
    if (keep)
        payload.slots[waveBase + subgroupBallotExclusiveBitCount(ballot)] = gl_LocalInvocationIndex;
    barrier();
    EmitMeshTasksEXT(sCount, 1u, 1u);
}
)";
    static const char* kMesh = R"(
#version 460
#extension GL_EXT_mesh_shader : require
layout(local_size_x = 32) in;
layout(triangles, max_vertices = 3, max_primitives = 1) out;
layout(location = 0) out vec3 vColor[];
struct Payload { uint slots[32]; };
taskPayloadSharedEXT Payload payload;
void main()
{
    uint slot = payload.slots[gl_WorkGroupID.x];
    SetMeshOutputsEXT(3u, 1u);
    float xOff = (slot == 5u) ? -0.5 : 0.5;
    vec3 col = (slot == 5u) ? vec3(1.0, 0.0, 0.0) : vec3(0.0, 1.0, 0.0);
    if (gl_LocalInvocationIndex == 0u)
    {
        gl_MeshVerticesEXT[0].gl_Position = vec4(xOff - 0.3, -0.5, 0.0, 1.0);
        gl_MeshVerticesEXT[1].gl_Position = vec4(xOff + 0.3, -0.5, 0.0, 1.0);
        gl_MeshVerticesEXT[2].gl_Position = vec4(xOff,        0.5, 0.0, 1.0);
        vColor[0] = col; vColor[1] = col; vColor[2] = col;
        gl_PrimitiveTriangleIndicesEXT[0] = uvec3(0u, 1u, 2u);
    }
}
)";
    static const char* kFrag = R"(
#version 460
layout(location = 0) in vec3 vColor;
layout(location = 0) out vec4 outColor;
void main() { outColor = vec4(vColor, 1.0); }
)";

    const uint32_t kDim = 32u;
    TextureDesc rtDesc{};
    rtDesc.width = rtDesc.height = kDim;
    rtDesc.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    rtDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::TransferSrc);
    TextureHandle rt = device->CreateTexture(rtDesc);
    ASSERT_TRUE(rt.IsValid());

    PipelineDesc pipeDesc{};
    pipeDesc.type = PipelineType::Mesh;
    pipeDesc.amplificationShader = CompileGlsl(kTask, shaderc_task_shader, "multi_obj.task");
    pipeDesc.meshShader = CompileGlsl(kMesh, shaderc_mesh_shader, "multi_obj.mesh");
    pipeDesc.pixelShader = CompileGlsl(kFrag, shaderc_fragment_shader, "multi_obj.frag");
    ASSERT_FALSE(pipeDesc.amplificationShader.empty());
    ASSERT_FALSE(pipeDesc.meshShader.empty());
    ASSERT_FALSE(pipeDesc.pixelShader.empty());
    pipeDesc.colorAttachmentFormats = {rtDesc.format};
    pipeDesc.rasterizationState.cullMode = CullModeFlagBits::None;
    pipeDesc.depthStencilState.depthTestEnable = false;
    pipeDesc.depthStencilState.depthWriteEnable = false;
    PipelineHandle pipe = device->CreatePipeline(pipeDesc);
    ASSERT_TRUE(pipe.IsValid());

    BufferHandle rb = device->CreateReadbackBuffer(static_cast<size_t>(kDim) * kDim * 4u);
    ASSERT_TRUE(rb.IsValid());
    BufferDesc argsDesc{};
    argsDesc.size = 3u * sizeof(uint32_t);
    argsDesc.usage = static_cast<uint32_t>(BufferUsage::Indirect | BufferUsage::TransferDst);
    BufferHandle args = device->CreateBuffer(argsDesc);
    ASSERT_TRUE(args.IsValid());
    const uint32_t grid[3]{1u, 1u, 1u};
    device->UpdateBuffer(args, 0, sizeof(grid), grid);

    for (bool indirect : {false, true})
    {
        SCOPED_TRACE(indirect ? "indirect" : "direct");
        auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
        cl->Begin();
        cl->Barrier(ResourceBarrier::CreateTextureBarrier(rt, ResourceState::Undefined, ResourceState::RenderTarget));
        RenderPassDesc rp{};
        rp.colorTargets[0] = rt;
        rp.colorTargetCount = 1u;
        rp.clearColor[0] = true;
        rp.clearColorValue[0] = {0.0f, 0.0f, 0.0f, 1.0f};
        cl->BeginRenderPass(rp);
        cl->SetViewport(0, 0, static_cast<float>(kDim), static_cast<float>(kDim));
        cl->SetScissor(0, 0, kDim, kDim);
        cl->SetPipeline(pipe);
        if (indirect)
            cl->DrawMeshTasksIndirect(args, 0);
        else
            cl->DrawMeshTasks(1u);
        cl->EndRenderPass();
        cl->Barrier(ResourceBarrier::CreateTextureBarrier(rt, ResourceState::RenderTarget, ResourceState::CopySource));
        cl->CopyTextureToBuffer(rt, rb, kDim, kDim);
        cl->End();
        device->ExecuteCommandLists({cl.get()});
        device->WaitForIdle();

        const auto* px = static_cast<const uint8_t*>(device->MapBuffer(rb));
        ASSERT_NE(px, nullptr);
        const size_t left = (16u * kDim + 8u) * 4u;
        const size_t right = (16u * kDim + 24u) * 4u;
        EXPECT_EQ(px[left + 0], 255u);
        EXPECT_EQ(px[left + 1], 0u);
        EXPECT_EQ(px[right + 0], 0u);
        EXPECT_EQ(px[right + 1], 255u);
        device->UnmapBuffer(rb);
    }

    device->DestroyBuffer(args);
    device->DestroyBuffer(rb);
    device->DestroyPipeline(pipe);
    device->DestroyTexture(rt);
    device->Shutdown();
}

TEST(MetalStaticMeshlets, CapabilityAndShippedShadersExecuteWithCullingAndTemporalParity)
{
    const Tests::ScopedEnvVar meshlets("GE_STATIC_MESHLETS", "1");
    const Tests::ScopedEnvVar temporal("GE_TEMPORAL_MESHLETS", "1");
    auto device = CreateHeadlessMetalDevice();
    if (!device)
        GTEST_SKIP() << "Metal backend unavailable";
    if (!device->GetCapabilities().supportsMeshShaders || !device->GetCapabilities().supportsBufferDeviceAddress ||
        !device->GetCapabilities().supportsShaderInt64)
        GTEST_SKIP() << "Metal static meshlets unsupported on this GPU";

    EXPECT_GT(device->GetCapabilities().staticMeshletDrawLimit, 0u);
    EXPECT_TRUE(device->GetCapabilities().supportsTemporalMeshlets);

    auto readSpv = [](const char* file) -> std::vector<uint8_t>
    {
        const std::string resolved = Utils::ResolveShaderPath((std::string("Shaders/") + file).c_str());
        auto bytes = Utils::ReadFile(resolved);
        if (!bytes.empty())
            return bytes;
        return Utils::ReadFile((GameEngine::TestPaths::StagedRoot() / "Shaders" / file).string());
    };

    const auto fwdTask = readSpv("static_meshlet_forward.task.spv");
    const auto fwdMesh = readSpv("static_meshlet_forward.mesh.spv");
    const auto earlyTask = readSpv("static_meshlet_early.task.spv");
    const auto earlyMesh = readSpv("static_meshlet_early.mesh.spv");
    const auto lateTask = readSpv("static_meshlet_late.task.spv");
    const auto lateMesh = readSpv("static_meshlet_late.mesh.spv");
    const auto depthMesh = readSpv("static_meshlet_depth.mesh.spv");
    const auto visTask = readSpv("cluster_lod_vis_mesh.task.spv");
    const auto visMesh = readSpv("cluster_lod_vis_mesh.mesh.spv");
    if (fwdTask.empty() || fwdMesh.empty() || earlyTask.empty() || earlyMesh.empty() ||
        lateTask.empty() || lateMesh.empty() || depthMesh.empty() || visTask.empty() || visMesh.empty())
        GTEST_SKIP() << "compiled meshlet SPIR-V shaders unavailable";

    std::vector<BufferHandle> buffers;
    auto upload = [&](const auto& data, BufferUsage usage) -> BufferHandle
    {
        BufferDesc desc{};
        desc.size = sizeof(data);
        desc.usage = static_cast<uint32_t>(usage);
        desc.memoryUsage = BufferMemoryUsage::Upload;
        const auto buf = device->CreateBuffer(desc);
        if (buf.IsValid())
        {
            device->UpdateBuffer(buf, 0, sizeof(data), &data);
            buffers.push_back(buf);
        }
        return buf;
    };
    auto addr = [&](const auto& data)
    {
        return device->GetBufferDeviceAddress(upload(data, BufferUsage::ShaderDeviceAddress | BufferUsage::Storage));
    };

    // 4 32-byte core vertices (slot 0 padding, 1..3 front-facing LH CCW triangle at z=0.625).
    const std::array<float, 32> core{
        0, 0, 0, 0, 0, 1, 0, 0,
        -0.375f, -0.75f, 0.625f, 0, 0, -1, 0, 0,
         0.375f, -0.75f, 0.625f, 0, 0, -1, 0, 0,
         0.0f,    0.75f, 0.625f, 0, 0, -1, 0, 0};
    // 12-word Range layout with disabled cone (0x7F000000u), front-facing cone (0,0,-1), and back-facing cone (0,0,+1).
    const uint32_t kConeFront = (0x00u) | (0x00u << 8u) | (static_cast<uint32_t>(static_cast<uint8_t>(int8_t{-127})) << 16u) | (2u << 24u);
    const uint32_t kConeBack = (0x00u) | (0x00u << 8u) | (static_cast<uint32_t>(static_cast<uint8_t>(int8_t{127})) << 16u) | (2u << 24u);
    const std::array<uint32_t, 22> topologyFront{
        0, 0x00010000u, 2,
        1, 15, 18,
        std::bit_cast<uint32_t>(-0.375f), std::bit_cast<uint32_t>(-0.75f), std::bit_cast<uint32_t>(0.625f), 0,
        std::bit_cast<uint32_t>(0.375f), std::bit_cast<uint32_t>(0.75f), std::bit_cast<uint32_t>(0.625f), 0, 3, 1,
        kConeFront, 0,
        0, 1, 2, 0x020100u};
    const std::array<uint32_t, 22> topologyConeBack{
        0, 0x00010000u, 2,
        1, 15, 18,
        std::bit_cast<uint32_t>(-0.375f), std::bit_cast<uint32_t>(-0.75f), std::bit_cast<uint32_t>(0.625f), 0,
        std::bit_cast<uint32_t>(0.375f), std::bit_cast<uint32_t>(0.75f), std::bit_cast<uint32_t>(0.625f), 0, 3, 1,
        kConeBack, 0,
        0, 1, 2, 0x020100u};
    const std::array<uint32_t, 22> topologyBack{
        0, 0x00010000u, 2,
        1, 15, 18,
        std::bit_cast<uint32_t>(-0.375f), std::bit_cast<uint32_t>(-0.75f), std::bit_cast<uint32_t>(0.625f), 0,
        std::bit_cast<uint32_t>(0.375f), std::bit_cast<uint32_t>(0.75f), std::bit_cast<uint32_t>(0.625f), 0, 3, 1,
        0x7F000000u, 0,
        0, 1, 2, 0x000102u}; // reversed (CW back-facing) winding
    const std::array<uint32_t, 5> record{3, 2, 2, 1, 1};
    const uint32_t count = 1u;
    const std::array<uint32_t, 3> slots{0, 1, 0};
    std::array<GPUInstance, 2> instances{};
    for (size_t i = 0; i < instances.size(); ++i)
    {
        instances[i].transform = GameEngine::Mathematics::Matrix4x4::Translation({i == 0 ? 0.5f : -0.5f, 0, 0});
        instances[i].materialIndex = i == 0 ? 37u : 89u;
        instances[i].custom0.x = i == 0 ? 14.0f : 71.0f;
    }
    std::array<GPUInstance, 2> offscreenInstances = instances;
    for (auto& inst : offscreenInstances)
        inst.transform = GameEngine::Mathematics::Matrix4x4::Translation({10.0f, 0.0f, 0.0f});
    CameraData camera{};
    camera.viewRel = GameEngine::Mathematics::Matrix4x4::Identity();
    camera.proj = GameEngine::Mathematics::Matrix4x4::Identity();
    camera.viewProjRel = GameEngine::Mathematics::Matrix4x4::Identity();
    const auto camBuf = upload(camera, BufferUsage::Uniform);
    ASSERT_TRUE(camBuf.IsValid());

    struct Push
    {
        uint64_t Slots, Instances;
        uint32_t Material, Pad;
        uint64_t Core, Tangent, Color, Index, Records, Count;
        uint32_t Index16, Flags;
    } push{addr(slots), addr(instances), ~0u, 0, addr(core), 0, 0,
           addr(topologyFront), addr(record), addr(count), 1u, 1u /* GE_MESHLET_FLAG_CULL_BACK */};
    const uint64_t backTopologyAddr = addr(topologyBack);
    const uint64_t coneBackTopologyAddr = addr(topologyConeBack);
    const uint64_t offscreenInstancesAddr = addr(offscreenInstances);

    constexpr char kFrag[] = R"(
#version 460
layout(location=6) flat in uint material;
layout(location=7) flat in vec4 custom;
layout(location=0) out vec4 color;
void main() { color = vec4(float(material)/255.0, custom.x/255.0, 1.0, 1.0); }
)";
    const auto fragSpv = CompileGlsl(kFrag, shaderc_fragment_shader, "metal_meshlet_id.frag");
    ASSERT_FALSE(fragSpv.empty());

    constexpr uint32_t kDim = 32u;
    TextureDesc colorDesc{};
    colorDesc.width = colorDesc.height = kDim;
    colorDesc.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    colorDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::TransferSrc);
    TextureDesc depthDesc = colorDesc;
    depthDesc.format = static_cast<uint32_t>(TextureFormat::D32_FLOAT);
    depthDesc.usage = static_cast<uint32_t>(TextureUsage::DepthStencil | TextureUsage::TransferSrc);
    auto colorTex = device->CreateTexture(colorDesc);
    auto depthTex = device->CreateTexture(depthDesc);
    auto colorRb = device->CreateReadbackBuffer(static_cast<size_t>(kDim) * kDim * 4u);
    auto depthRb = device->CreateReadbackBuffer(static_cast<size_t>(kDim) * kDim * sizeof(float));
    ASSERT_TRUE(colorTex.IsValid() && depthTex.IsValid() && colorRb.IsValid() && depthRb.IsValid());

    DescriptorSetDesc camSetDesc{};
    camSetDesc.layout.bindings.push_back({5, DescriptorType::UniformBuffer, 1, kShaderStageTask | kShaderStageMesh});
    DescriptorSetHandle camSet = device->CreateDescriptorSet(camSetDesc);
    ASSERT_TRUE(camSet.IsValid());
    device->UpdateBufferBinding(camSet, 5, camBuf, 0, sizeof(camera));

    auto runStatic = [&](const std::vector<uint8_t>& taskSpv, const std::vector<uint8_t>& meshSpv,
                         bool depthOnly, const Push& constants)
    {
        PipelineDesc pd{};
        pd.type = PipelineType::Mesh;
        pd.amplificationShader = taskSpv;
        pd.meshShader = meshSpv;
        if (!depthOnly)
        {
            pd.pixelShader = fragSpv;
            pd.colorAttachmentFormats = {colorDesc.format};
        }
        pd.depthAttachmentFormat = depthDesc.format;
        pd.EnableDepthTest(true);
        pd.depthStencilState.depthWriteEnable = true;
        pd.depthStencilState.depthCompareOp = CompareOp::GreaterOrEqual;
        pd.rasterizationState.cullMode = CullModeFlagBits::None;
        pd.descriptorSetLayouts = {camSetDesc.layout};
        pd.pushConstantSize = sizeof(Push);
        pd.pushConstantStagesMask = kShaderStageTask | kShaderStageMesh;
        PipelineHandle p = device->CreatePipeline(pd);
        EXPECT_TRUE(p.IsValid());
        if (!p.IsValid())
            return false;

        auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
        cl->Begin();
        if (!depthOnly)
            cl->Barrier(ResourceBarrier::CreateTextureBarrier(colorTex, ResourceState::Undefined, ResourceState::RenderTarget));
        cl->Barrier(ResourceBarrier::CreateTextureBarrier(depthTex, ResourceState::Undefined, ResourceState::DepthWrite));
        RenderPassDesc rp{};
        if (!depthOnly)
        {
            rp.colorTargets[0] = colorTex;
            rp.colorTargetCount = 1u;
            rp.clearColor[0] = true;
        }
        rp.depthTarget = depthTex;
        rp.clearDepth = true;
        rp.clearDepthValue = 0.0f;
        rp.depthStoreOp = RenderPassDesc::StoreOp::Store;
        cl->BeginRenderPass(rp);
        cl->SetViewport(0, 0, static_cast<float>(kDim), static_cast<float>(kDim));
        cl->SetScissor(0, 0, kDim, kDim);
        cl->SetPipeline(p);
        cl->BindDescriptorSet(0, camSet, p);
        cl->SetConstants(0, sizeof(Push), &constants);
        cl->DrawMeshTasks(2u);
        cl->EndRenderPass();
        if (!depthOnly)
        {
            cl->Barrier(ResourceBarrier::CreateTextureBarrier(colorTex, ResourceState::RenderTarget, ResourceState::CopySource));
            cl->CopyTextureToBuffer(colorTex, colorRb, kDim, kDim);
        }
        cl->Barrier(ResourceBarrier::CreateTextureBarrier(depthTex, ResourceState::DepthWrite, ResourceState::CopySource));
        cl->CopyTextureToBuffer(depthTex, depthRb, kDim, kDim);
        cl->End();
        device->ExecuteCommandLists({cl.get()});
        device->WaitForIdle();
        device->DestroyPipeline(p);
        return true;
    };

    // 1. Forward static meshlet: front-facing passes and writes exact identities + depth.
    ASSERT_TRUE(runStatic(fwdTask, fwdMesh, false, push));
    {
        const auto* c = static_cast<const uint32_t*>(device->MapBuffer(colorRb));
        const auto* d = static_cast<const float*>(device->MapBuffer(depthRb));
        ASSERT_NE(c, nullptr);
        ASSERT_NE(d, nullptr);
        EXPECT_EQ(d[16u * kDim + 8u], 0.625f);
        EXPECT_EQ(d[16u * kDim + 24u], 0.625f);
        EXPECT_EQ(c[16u * kDim + 8u] & 0xFFFFu, 89u | (71u << 8u));
        EXPECT_EQ(c[16u * kDim + 24u] & 0xFFFFu, 37u | (14u << 8u));
        device->UnmapBuffer(colorRb);
        device->UnmapBuffer(depthRb);
    }

    // 2. Per-primitive backface culling rejects reversed winding with CULL_BACK.
    Push culledPush = push;
    culledPush.Index = backTopologyAddr;
    ASSERT_TRUE(runStatic(fwdTask, fwdMesh, false, culledPush));
    {
        const auto* d = static_cast<const float*>(device->MapBuffer(depthRb));
        ASSERT_NE(d, nullptr);
        EXPECT_EQ(d[16u * kDim + 8u], 0.0f);
        EXPECT_EQ(d[16u * kDim + 24u], 0.0f);
        device->UnmapBuffer(depthRb);
    }

    // 2b. Normal-cone backface culling rejects back-facing cone with CULL_BACK, keeps two-sided (Flags=0).
    Push coneCulledPush = push;
    coneCulledPush.Index = coneBackTopologyAddr;
    coneCulledPush.Flags = 1u;
    ASSERT_TRUE(runStatic(fwdTask, fwdMesh, false, coneCulledPush));
    {
        const auto* d = static_cast<const float*>(device->MapBuffer(depthRb));
        ASSERT_NE(d, nullptr);
        EXPECT_EQ(d[16u * kDim + 8u], 0.0f);
        EXPECT_EQ(d[16u * kDim + 24u], 0.0f);
        device->UnmapBuffer(depthRb);
    }
    coneCulledPush.Flags = 0u;
    ASSERT_TRUE(runStatic(fwdTask, fwdMesh, false, coneCulledPush));
    {
        const auto* d = static_cast<const float*>(device->MapBuffer(depthRb));
        ASSERT_NE(d, nullptr);
        EXPECT_EQ(d[16u * kDim + 8u], 0.625f);
        EXPECT_EQ(d[16u * kDim + 24u], 0.625f);
        device->UnmapBuffer(depthRb);
    }

    // 2c. Task-stage frustum culling rejects out-of-frustum instances.
    Push frustumCulledPush = push;
    frustumCulledPush.Instances = offscreenInstancesAddr;
    ASSERT_TRUE(runStatic(fwdTask, fwdMesh, false, frustumCulledPush));
    {
        const auto* d = static_cast<const float*>(device->MapBuffer(depthRb));
        ASSERT_NE(d, nullptr);
        EXPECT_EQ(d[16u * kDim + 8u], 0.0f);
        EXPECT_EQ(d[16u * kDim + 24u], 0.0f);
        device->UnmapBuffer(depthRb);
    }

    // 3. Position-only depth meshlet writes matching Reverse-Z depth.
    ASSERT_TRUE(runStatic(fwdTask, depthMesh, true, push));
    {
        const auto* d = static_cast<const float*>(device->MapBuffer(depthRb));
        ASSERT_NE(d, nullptr);
        EXPECT_EQ(d[16u * kDim + 8u], 0.625f);
        EXPECT_EQ(d[16u * kDim + 24u], 0.625f);
        device->UnmapBuffer(depthRb);
    }

    // 4. Verify temporal early/late and ClusterLOD visbuffer mesh shaders translate and build PSOs on Metal.
    const auto emptyHistory = std::array<uint32_t, 65536>{};
    struct TemporalPush
    {
        Push Geometry;
        uint64_t Previous, Current, Counters;
        uint32_t PreviousEpoch, CurrentEpoch, RecoveryOnly, Pad;
    };
    EXPECT_EQ(sizeof(TemporalPush), 120u);
    (void)emptyHistory;
    {
        PipelineDesc earlyPd{};
        earlyPd.type = PipelineType::Mesh;
        earlyPd.amplificationShader = earlyTask;
        earlyPd.meshShader = earlyMesh;
        earlyPd.pixelShader = fragSpv;
        earlyPd.colorAttachmentFormats = {colorDesc.format};
        earlyPd.depthAttachmentFormat = depthDesc.format;
        earlyPd.descriptorSetLayouts = {camSetDesc.layout};
        earlyPd.pushConstantSize = sizeof(TemporalPush);
        earlyPd.pushConstantStagesMask = kShaderStageTask | kShaderStageMesh;
        const PipelineHandle earlyPipe = device->CreatePipeline(earlyPd);
        EXPECT_TRUE(earlyPipe.IsValid());
        if (earlyPipe.IsValid()) device->DestroyPipeline(earlyPipe);

        DescriptorSetLayoutDesc hzbLayout{};
        hzbLayout.bindings.push_back({0, DescriptorType::CombinedImageSampler, 1, kShaderStageTask | kShaderStageMesh});
        PipelineDesc latePd = earlyPd;
        latePd.amplificationShader = lateTask;
        latePd.meshShader = lateMesh;
        latePd.descriptorSetLayouts = {camSetDesc.layout, DescriptorSetLayoutDesc{}, hzbLayout};
        const PipelineHandle latePipe = device->CreatePipeline(latePd);
        EXPECT_TRUE(latePipe.IsValid());
        if (latePipe.IsValid()) device->DestroyPipeline(latePipe);
    }
    {
        const uint32_t tm = kShaderStageTask | kShaderStageMesh;
        DescriptorSetLayoutDesc visLayout{};
        visLayout.bindings.push_back({0, DescriptorType::UniformBuffer, 1, tm});
        for (uint32_t b : {1u, 2u, 3u, 4u, 5u, 6u})
            visLayout.bindings.push_back({b, DescriptorType::StorageBuffer, 1, tm});
        visLayout.bindings.push_back({7, DescriptorType::CombinedImageSampler, 1, tm});
        for (uint32_t b : {8u, 9u})
            visLayout.bindings.push_back({b, DescriptorType::StorageBuffer, 1, kShaderStageMesh});
        visLayout.bindings.push_back({10, DescriptorType::StorageBuffer, 1, kShaderStageFragment});
        DescriptorSetLayoutDesc bindlessLayout{};
        bindlessLayout.bindings.push_back({0u, DescriptorType::Texture,
                                           std::max<uint32_t>(1u, device->GetCapabilities().maxBindlessTextures),
                                           kShaderStageFragment});
        bindlessLayout.bindings.push_back({1u, DescriptorType::Sampler, 16u, kShaderStageFragment});
        const auto visFrag = readSpv("cluster_lod_vis_mesh.frag.spv");
        if (!visFrag.empty())
        {
            PipelineDesc visPd{};
            visPd.type = PipelineType::Mesh;
            visPd.amplificationShader = visTask;
            visPd.meshShader = visMesh;
            visPd.pixelShader = visFrag;
            visPd.colorAttachmentFormats = {static_cast<uint32_t>(TextureFormat::R32G32_UINT)};
            visPd.depthAttachmentFormat = depthDesc.format;
            visPd.descriptorSetLayouts = {visLayout, bindlessLayout};
            visPd.pushConstantSize = 16u;
            visPd.pushConstantStagesMask = kShaderStageFragment;
            const PipelineHandle visPipe = device->CreatePipeline(visPd);
            EXPECT_TRUE(visPipe.IsValid());
            if (visPipe.IsValid()) device->DestroyPipeline(visPipe);
        }
    }

    device->DestroyDescriptorSet(camSet);
    device->DestroyBuffer(depthRb);
    device->DestroyBuffer(colorRb);
    device->DestroyTexture(depthTex);
    device->DestroyTexture(colorTex);
    for (const BufferHandle b : buffers)
        device->DestroyBuffer(b);
    device->Shutdown();
}

TEST(MetalStaticMeshlets, SmartDefaultPolicyAndEnvOverride)
{
    {
        const Tests::ScopedEnvVar unsetMeshlets("GE_STATIC_MESHLETS", nullptr);
        const Tests::ScopedEnvVar unsetTemporal("GE_TEMPORAL_MESHLETS", nullptr);
        auto device = CreateHeadlessMetalDevice();
        if (!device)
            GTEST_SKIP() << "Metal backend unavailable";
        const auto& caps = device->GetCapabilities();
        EXPECT_EQ(caps.staticMeshletDrawLimit, 0u);
        EXPECT_FALSE(caps.supportsTemporalMeshlets);
        device->Shutdown();
    }
    {
        const Tests::ScopedEnvVar enableMeshlets("GE_STATIC_MESHLETS", "1");
        const Tests::ScopedEnvVar unsetTemporal("GE_TEMPORAL_MESHLETS", nullptr);
        auto device = CreateHeadlessMetalDevice();
        if (!device)
            GTEST_SKIP() << "Metal backend unavailable";
        const auto& caps = device->GetCapabilities();
        if (!caps.supportsMeshShaders || !caps.supportsBufferDeviceAddress || !caps.supportsShaderInt64)
            GTEST_SKIP() << "Metal static meshlets unsupported on this GPU";
        EXPECT_GT(caps.staticMeshletDrawLimit, 0u);
        EXPECT_FALSE(caps.supportsTemporalMeshlets);
        device->Shutdown();
    }
    {
        const Tests::ScopedEnvVar disableMeshlets("GE_STATIC_MESHLETS", "0");
        const Tests::ScopedEnvVar enableTemporal("GE_TEMPORAL_MESHLETS", "1");
        auto device = CreateHeadlessMetalDevice();
        if (!device)
            GTEST_SKIP() << "Metal backend unavailable";
        const auto& caps = device->GetCapabilities();
        EXPECT_EQ(caps.staticMeshletDrawLimit, 0u);
        EXPECT_FALSE(caps.supportsTemporalMeshlets);
        device->Shutdown();
    }
}

// Mirrors the engine's GE_INSTANCED path: the vertex shader fetches its data
// through a GL_EXT_buffer_reference address delivered in push constants.
TEST(MetalSpirvPipeline, VertexShaderReadsBufferDeviceAddress)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    static const char* kVert = R"(
#version 450
#extension GL_EXT_buffer_reference : require
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer PositionsRef {
    vec4 positions[];
};
layout(push_constant) uniform Push { PositionsRef positionsRef; } uPush;
void main()
{
    gl_Position = uPush.positionsRef.positions[gl_VertexIndex];
}
)";
    static const char* kFrag = R"(
#version 450
layout(location = 0) out vec4 outColor;
void main() { outColor = vec4(0.0, 1.0, 0.0, 1.0); }
)";
    std::vector<uint8_t> vertSpv = CompileGlsl(kVert, shaderc_vertex_shader, "bda.vert");
    std::vector<uint8_t> fragSpv = CompileGlsl(kFrag, shaderc_fragment_shader, "bda.frag");
    ASSERT_FALSE(vertSpv.empty());
    ASSERT_FALSE(fragSpv.empty());

    // Fullscreen-ish triangle stored in a BDA-addressable buffer.
    const float positions[3][4] = {{-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}};
    BufferDesc posDesc{};
    posDesc.size = sizeof(positions);
    posDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::ShaderDeviceAddress);
    BufferHandle posBuffer = device->CreateBuffer(posDesc);
    ASSERT_TRUE(posBuffer.IsValid());
    device->UpdateBuffer(posBuffer, 0, sizeof(positions), positions);
    const uint64_t address = device->GetBufferDeviceAddress(posBuffer);
    ASSERT_NE(address, 0u);

    constexpr uint32_t kRtDim = 16;
    TextureDesc rtDesc{};
    rtDesc.width = kRtDim;
    rtDesc.height = kRtDim;
    rtDesc.format = static_cast<uint32_t>(TextureFormat::BGRA8_UNORM);
    rtDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::TransferSrc);
    TextureHandle rt = device->CreateTexture(rtDesc);
    ASSERT_TRUE(rt.IsValid());

    PipelineDesc pipelineDesc{};
    pipelineDesc.type = PipelineType::Graphics;
    pipelineDesc.vertexShader = vertSpv;
    pipelineDesc.pixelShader = fragSpv;
    pipelineDesc.colorAttachmentFormats = {static_cast<uint32_t>(TextureFormat::BGRA8_UNORM)};
    pipelineDesc.rasterizationState.cullMode = CullModeFlagBits::None;
    pipelineDesc.depthStencilState.depthTestEnable = false;
    pipelineDesc.depthStencilState.depthWriteEnable = false;
    pipelineDesc.pushConstantSize = 8;
    pipelineDesc.pushConstantStagesMask = kShaderStageVertex;
    pipelineDesc.debugName = "MetalBdaTriangle";
    PipelineHandle pipeline = device->CreatePipeline(pipelineDesc);
    ASSERT_TRUE(pipeline.IsValid());

    BufferDesc readbackDesc{};
    readbackDesc.size = static_cast<size_t>(kRtDim) * kRtDim * 4;
    readbackDesc.usage = static_cast<uint32_t>(BufferUsage::TransferDst);
    BufferHandle readback = device->CreateBuffer(readbackDesc);

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    RenderPassDesc pass{};
    pass.colorTargets[0] = rt;
    pass.colorTargetCount = 1;
    pass.clearColor[0] = true;
    pass.clearColorValue[0].r = 1.0f;
    pass.clearColorValue[0].g = 0.0f;
    pass.clearColorValue[0].b = 0.0f;
    pass.clearColorValue[0].a = 1.0f;
    pass.depthTarget = INVALID_TEXTURE_HANDLE;
    pass.clearDepth = false;
    cl->BeginRenderPass(pass);
    cl->SetPipeline(pipeline);
    cl->SetConstants(0, sizeof(address), &address);
    cl->SetViewport(0.0f, 0.0f, static_cast<float>(kRtDim), static_cast<float>(kRtDim));
    cl->SetScissor(0, 0, kRtDim, kRtDim);
    cl->Draw(3);
    cl->EndRenderPass();
    cl->Barrier(ResourceBarrier::CreateTextureBarrier(rt, ResourceState::RenderTarget, ResourceState::CopySource));
    cl->CopyTextureToBuffer(rt, readback, kRtDim, kRtDim);
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->WaitForIdle();

    const uint8_t* mapped = static_cast<const uint8_t*>(device->MapBuffer(readback));
    ASSERT_NE(mapped, nullptr);
    const uint8_t* center = mapped + ((kRtDim / 2) * kRtDim + kRtDim / 2) * 4;
    EXPECT_EQ(center[1], 255u) << "BDA-sourced triangle did not rasterize (G channel)";
    EXPECT_EQ(center[2], 0u) << "R channel";

    device->DestroyBuffer(readback);
    device->DestroyBuffer(posBuffer);
    device->DestroyTexture(rt);
    device->Shutdown();
}

// Directional shadows enable depth clamping so casters in front of the
// arbitrary shadow-camera near plane are pancaked onto that plane instead of
// disappearing. Metal owns this state on the render encoder rather than the
// pipeline object, so exercise the full PipelineDesc -> encoder path.
TEST(MetalSpirvPipeline, DepthClampRasterizesGeometryBeyondNearPlane)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    static const char* kVert = R"(
#version 450
void main()
{
    const vec2 positions[3] = vec2[3](
        vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    // Metal's clip-space depth range is [0, w]. The whole triangle is in
    // front of the near plane: Clip rejects it, Clamp rasterizes it.
    gl_Position = vec4(positions[gl_VertexIndex], -0.5, 1.0);
}
)";
    static const char* kFrag = R"(
#version 450
layout(location = 0) out vec4 outColor;
void main() { outColor = vec4(0.0, 1.0, 0.0, 1.0); }
)";
    const std::vector<uint8_t> vertSpv = CompileGlsl(kVert, shaderc_vertex_shader, "depth-clamp.vert");
    const std::vector<uint8_t> fragSpv = CompileGlsl(kFrag, shaderc_fragment_shader, "depth-clamp.frag");
    ASSERT_FALSE(vertSpv.empty());
    ASSERT_FALSE(fragSpv.empty());

    constexpr uint32_t kRtDim = 16;
    TextureDesc rtDesc{};
    rtDesc.width = kRtDim;
    rtDesc.height = kRtDim;
    rtDesc.format = static_cast<uint32_t>(TextureFormat::BGRA8_UNORM);
    rtDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::TransferSrc);
    const TextureHandle rt = device->CreateTexture(rtDesc);
    ASSERT_TRUE(rt.IsValid());

    PipelineDesc pipelineDesc{};
    pipelineDesc.type = PipelineType::Graphics;
    pipelineDesc.vertexShader = vertSpv;
    pipelineDesc.pixelShader = fragSpv;
    pipelineDesc.colorAttachmentFormats = {static_cast<uint32_t>(TextureFormat::BGRA8_UNORM)};
    pipelineDesc.rasterizationState.cullMode = CullModeFlagBits::None;
    pipelineDesc.rasterizationState.depthClampEnable = true;
    pipelineDesc.depthStencilState.depthTestEnable = false;
    pipelineDesc.depthStencilState.depthWriteEnable = false;
    pipelineDesc.debugName = "MetalDepthClampTriangle";
    const PipelineHandle pipeline = device->CreatePipeline(pipelineDesc);
    ASSERT_TRUE(pipeline.IsValid());

    BufferDesc readbackDesc{};
    readbackDesc.size = static_cast<size_t>(kRtDim) * kRtDim * 4;
    readbackDesc.usage = static_cast<uint32_t>(BufferUsage::TransferDst);
    BufferHandle readback = device->CreateBuffer(readbackDesc);
    ASSERT_TRUE(readback.IsValid());

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    RenderPassDesc pass{};
    pass.colorTargets[0] = rt;
    pass.colorTargetCount = 1;
    pass.clearColor[0] = true;
    pass.clearColorValue[0].r = 1.0f;
    pass.clearColorValue[0].a = 1.0f;
    cl->BeginRenderPass(pass);
    cl->SetPipeline(pipeline);
    cl->SetViewport(0.0f, 0.0f, static_cast<float>(kRtDim), static_cast<float>(kRtDim));
    cl->SetScissor(0, 0, kRtDim, kRtDim);
    cl->Draw(3);
    cl->EndRenderPass();
    cl->Barrier(ResourceBarrier::CreateTextureBarrier(rt, ResourceState::RenderTarget, ResourceState::CopySource));
    cl->CopyTextureToBuffer(rt, readback, kRtDim, kRtDim);
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->WaitForIdle();

    const uint8_t* mapped = static_cast<const uint8_t*>(device->MapBuffer(readback));
    ASSERT_NE(mapped, nullptr);
    const uint8_t* center = mapped + ((kRtDim / 2) * kRtDim + kRtDim / 2) * 4;
    EXPECT_EQ(center[1], 255u) << "near-plane-clamped triangle did not rasterize";
    EXPECT_EQ(center[2], 0u) << "red clear remained; Metal clipped the triangle";

    device->DestroyBuffer(readback);
    device->DestroyTexture(rt);
    device->Shutdown();
}

TEST(MetalSpirvPipeline, RetainsExtraVertexStreamsAcrossRenderEncoders)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
        GTEST_SKIP() << "Metal backend unavailable";

    static constexpr char kVertexShader[] = R"(
#version 450
layout(location = 14) in vec2 position;
layout(location = 15) in vec2 color;
layout(location = 0) out vec2 vertexColor;
void main() {
    gl_Position = vec4(position, 0.5, 1.0);
    vertexColor = color;
}
)";
    static constexpr char kFragmentShader[] = R"(
#version 450
layout(location = 0) in vec2 vertexColor;
layout(location = 0) out vec4 outColor;
void main() { outColor = vec4(vertexColor, 0.0, 1.0); }
)";
    using GameEngine::Mathematics::Vector2;
    const std::array<Vector2, 3> positions{{{-1.0f, -1.0f}, {3.0f, -1.0f}, {-1.0f, 3.0f}}};
    const std::array<Vector2, 3> colors{{{0.0f, 1.0f}, {0.0f, 1.0f}, {0.0f, 1.0f}}};
    BufferDesc vertexDesc{};
    vertexDesc.size = sizeof(positions);
    vertexDesc.usage = static_cast<uint32_t>(BufferUsage::Vertex | BufferUsage::TransferDst);
    const BufferHandle positionBuffer = device->CreateBuffer(vertexDesc);
    const BufferHandle colorBuffer = device->CreateBuffer(vertexDesc);
    ASSERT_TRUE(positionBuffer.IsValid());
    ASSERT_TRUE(colorBuffer.IsValid());
    device->UpdateBuffer(positionBuffer, 0, sizeof(positions), positions.data());
    device->UpdateBuffer(colorBuffer, 0, sizeof(colors), colors.data());

    PipelineDesc pipelineDesc{};
    pipelineDesc.type = PipelineType::Graphics;
    pipelineDesc.vertexShader = CompileGlsl(kVertexShader, shaderc_vertex_shader, "retained-uv-streams.vert");
    pipelineDesc.pixelShader = CompileGlsl(kFragmentShader, shaderc_fragment_shader, "retained-uv-streams.frag");
    ASSERT_FALSE(pipelineDesc.vertexShader.empty());
    ASSERT_FALSE(pipelineDesc.pixelShader.empty());
    pipelineDesc.vertexBindings = {{VertexBinding::UV6, sizeof(Vector2), 0},
                                   {VertexBinding::UV7, sizeof(Vector2), 0}};
    pipelineDesc.vertexAttributes = {{VertexLocation::UV6, VertexBinding::UV6, Format::R32G32_FLOAT, 0},
                                     {VertexLocation::UV7, VertexBinding::UV7, Format::R32G32_FLOAT, 0}};
    constexpr auto kColorFormat = static_cast<uint32_t>(TextureFormat::BGRA8_UNORM);
    pipelineDesc.colorAttachmentFormats = {kColorFormat};
    pipelineDesc.rasterizationState.cullMode = CullModeFlagBits::None;
    pipelineDesc.depthStencilState.depthTestEnable = false;
    pipelineDesc.depthStencilState.depthWriteEnable = false;
    const PipelineHandle pipeline = device->CreatePipeline(pipelineDesc);
    ASSERT_TRUE(pipeline.IsValid());

    constexpr uint32_t kSide = 16;
    TextureDesc targetDesc{};
    targetDesc.width = kSide;
    targetDesc.height = kSide;
    targetDesc.format = kColorFormat;
    targetDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::TransferSrc);
    const TextureHandle target = device->CreateTexture(targetDesc);
    ASSERT_TRUE(target.IsValid());

    BufferDesc readbackDesc{};
    readbackDesc.size = kSide * kSide * 4;
    readbackDesc.usage = static_cast<uint32_t>(BufferUsage::TransferDst);
    const BufferHandle readback = device->CreateBuffer(readbackDesc);
    ASSERT_TRUE(readback.IsValid());

    auto commands = device->CreateCommandList(IDevice::QueueType::Graphics);
    commands->Begin();
    commands->SetVertexBuffer(positionBuffer, VertexBinding::UV6);
    ASSERT_EQ(MetalCommandListTestAccess::GetRetainedVertexBuffer(*commands, VertexBinding::UV6), positionBuffer);

    RenderPassDesc pass{};
    pass.colorTargets[0] = target;
    pass.colorTargetCount = 1;
    pass.clearColor[0] = true;
    pass.clearColorValue[0].r = 1.0f;
    pass.clearColorValue[0].a = 1.0f;
    commands->BeginRenderPass(pass);
    commands->SetVertexBuffer(colorBuffer, VertexBinding::UV7);
    commands->EndRenderPass();
    ASSERT_EQ(MetalCommandListTestAccess::GetRetainedVertexBuffer(*commands, VertexBinding::UV7), colorBuffer);

    commands->BeginRenderPass(pass);
    commands->SetPipeline(pipeline);
    commands->SetViewport(0.0f, 0.0f, kSide, kSide);
    commands->SetScissor(0, 0, kSide, kSide);
    commands->Draw(3);
    commands->EndRenderPass();
    commands->Barrier(ResourceBarrier::CreateTextureBarrier(target, ResourceState::RenderTarget, ResourceState::CopySource));
    commands->CopyTextureToBuffer(target, readback, kSide, kSide);
    commands->End();
    device->ExecuteCommandLists({commands.get()});
    device->WaitForIdle();

    const auto* pixels = static_cast<const uint8_t*>(device->MapBuffer(readback));
    ASSERT_NE(pixels, nullptr);
    const auto* center = pixels + ((kSide / 2) * kSide + kSide / 2) * 4;
    EXPECT_EQ(center[1], 255u);
    EXPECT_EQ(center[2], 0u);

    device->DestroyBuffer(readback);
    device->DestroyTexture(target);
    device->DestroyBuffer(colorBuffer);
    device->DestroyBuffer(positionBuffer);
    device->Shutdown();
}

// The shared skinned depth pipeline of an eight-influence mesh declares the
// Joints1 / Weights1 bindings (6 and 7) while its vertex shader reads neither.
// Vulkan accepts a binding that no attribute reads; Metal's vertex descriptor
// aborts the process when it carries a layout for a buffer no attribute names.
TEST(MetalSpirvPipeline, VertexBindingThatNoAttributeReadsStillDraws)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    static const char* kVert = R"(
#version 450
layout(location = 0) in vec2 inPosition;
void main() { gl_Position = vec4(inPosition, 0.5, 1.0); }
)";
    static const char* kFrag = R"(
#version 450
layout(location = 0) out vec4 outColor;
void main() { outColor = vec4(0.0, 1.0, 0.0, 1.0); }
)";
    const std::vector<uint8_t> vertSpv = CompileGlsl(kVert, shaderc_vertex_shader, "unread-binding.vert");
    const std::vector<uint8_t> fragSpv = CompileGlsl(kFrag, shaderc_fragment_shader, "unread-binding.frag");
    ASSERT_FALSE(vertSpv.empty());
    ASSERT_FALSE(fragSpv.empty());

    constexpr uint32_t kRtDim = 16;
    TextureDesc rtDesc{};
    rtDesc.width = kRtDim;
    rtDesc.height = kRtDim;
    rtDesc.format = static_cast<uint32_t>(TextureFormat::BGRA8_UNORM);
    rtDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::TransferSrc);
    const TextureHandle rt = device->CreateTexture(rtDesc);
    ASSERT_TRUE(rt.IsValid());

    // A triangle that covers the whole target, read from binding 0. Bindings 6 and 7 carry the
    // strides of the second joint and weight streams and are bound at draw time, as the depth
    // pass binds them, but no attribute reads them.
    const float positions[] = {-1.0f, -1.0f, 3.0f, -1.0f, -1.0f, 3.0f};
    BufferDesc vbDesc{};
    vbDesc.size = sizeof(positions);
    vbDesc.usage = static_cast<uint32_t>(BufferUsage::Vertex | BufferUsage::TransferDst);
    const BufferHandle positionBuffer = device->CreateBuffer(vbDesc);
    ASSERT_TRUE(positionBuffer.IsValid());
    device->UpdateBuffer(positionBuffer, 0, sizeof(positions), positions);
    BufferDesc unreadDesc{};
    unreadDesc.size = 3 * 16;
    unreadDesc.usage = static_cast<uint32_t>(BufferUsage::Vertex);
    const BufferHandle unreadBuffer = device->CreateBuffer(unreadDesc);
    ASSERT_TRUE(unreadBuffer.IsValid());

    PipelineDesc pipelineDesc{};
    pipelineDesc.type = PipelineType::Graphics;
    pipelineDesc.vertexShader = vertSpv;
    pipelineDesc.pixelShader = fragSpv;
    pipelineDesc.vertexBindings = {{0, 2 * sizeof(float), 0}, {6, 8, 0}, {7, 16, 0}};
    pipelineDesc.vertexAttributes = {{0, 0, Format::R32G32_FLOAT, 0}};
    pipelineDesc.colorAttachmentFormats = {static_cast<uint32_t>(TextureFormat::BGRA8_UNORM)};
    pipelineDesc.rasterizationState.cullMode = CullModeFlagBits::None;
    pipelineDesc.depthStencilState.depthTestEnable = false;
    pipelineDesc.depthStencilState.depthWriteEnable = false;
    pipelineDesc.debugName = "MetalUnreadVertexBinding";
    const PipelineHandle pipeline = device->CreatePipeline(pipelineDesc);
    ASSERT_TRUE(pipeline.IsValid());

    BufferDesc readbackDesc{};
    readbackDesc.size = static_cast<size_t>(kRtDim) * kRtDim * 4;
    readbackDesc.usage = static_cast<uint32_t>(BufferUsage::TransferDst);
    BufferHandle readback = device->CreateBuffer(readbackDesc);
    ASSERT_TRUE(readback.IsValid());

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    RenderPassDesc pass{};
    pass.colorTargets[0] = rt;
    pass.colorTargetCount = 1;
    pass.clearColor[0] = true;
    pass.clearColorValue[0].r = 1.0f;
    pass.clearColorValue[0].a = 1.0f;
    cl->BeginRenderPass(pass);
    cl->SetPipeline(pipeline);
    cl->SetViewport(0.0f, 0.0f, static_cast<float>(kRtDim), static_cast<float>(kRtDim));
    cl->SetScissor(0, 0, kRtDim, kRtDim);
    cl->SetVertexBuffer(positionBuffer, 0);
    cl->SetVertexBuffer(unreadBuffer, 6);
    cl->SetVertexBuffer(unreadBuffer, 7);
    cl->Draw(3);
    cl->EndRenderPass();
    cl->Barrier(ResourceBarrier::CreateTextureBarrier(rt, ResourceState::RenderTarget, ResourceState::CopySource));
    cl->CopyTextureToBuffer(rt, readback, kRtDim, kRtDim);
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->WaitForIdle();

    const uint8_t* mapped = static_cast<const uint8_t*>(device->MapBuffer(readback));
    ASSERT_NE(mapped, nullptr);
    const uint8_t* center = mapped + ((kRtDim / 2) * kRtDim + kRtDim / 2) * 4;
    EXPECT_EQ(center[1], 255u) << "the triangle read from binding 0 did not rasterize";
    EXPECT_EQ(center[2], 0u) << "red clear remained";

    device->DestroyBuffer(readback);
    device->DestroyBuffer(unreadBuffer);
    device->DestroyBuffer(positionBuffer);
    device->DestroyTexture(rt);
    device->Shutdown();
}

namespace
{
// A quad that covers the whole target, drawn as a four-vertex triangle strip. A triangle list
// over the same four vertices covers only half of the target.
struct StripQuadScene
{
    static constexpr uint32_t kDim = 16;
    TextureHandle Target;
    BufferHandle Positions;
    BufferHandle Indices;
    BufferHandle Readback;
    PipelineHandle Pipeline;
};

StripQuadScene CreateStripQuadScene(IDevice& device)
{
    static const char* kVert = R"(
#version 450
layout(location = 0) in vec2 inPosition;
void main() { gl_Position = vec4(inPosition, 0.5, 1.0); }
)";
    static const char* kFrag = R"(
#version 450
layout(location = 0) out vec4 outColor;
void main() { outColor = vec4(0.0, 1.0, 0.0, 1.0); }
)";
    StripQuadScene scene;
    TextureDesc targetDesc{};
    targetDesc.width = StripQuadScene::kDim;
    targetDesc.height = StripQuadScene::kDim;
    targetDesc.format = static_cast<uint32_t>(TextureFormat::BGRA8_UNORM);
    targetDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::TransferSrc);
    scene.Target = device.CreateTexture(targetDesc);

    const float positions[] = {-1.0f, -1.0f, 1.0f, -1.0f, -1.0f, 1.0f, 1.0f, 1.0f};
    BufferDesc positionDesc{};
    positionDesc.size = sizeof(positions);
    positionDesc.usage = static_cast<uint32_t>(BufferUsage::Vertex | BufferUsage::TransferDst);
    scene.Positions = device.CreateBuffer(positionDesc);
    device.UpdateBuffer(scene.Positions, 0, sizeof(positions), positions);

    const uint16_t indices[] = {0, 1, 2, 3};
    BufferDesc indexDesc{};
    indexDesc.size = sizeof(indices);
    indexDesc.usage = static_cast<uint32_t>(BufferUsage::Index | BufferUsage::TransferDst);
    scene.Indices = device.CreateBuffer(indexDesc);
    device.UpdateBuffer(scene.Indices, 0, sizeof(indices), indices);

    BufferDesc readbackDesc{};
    readbackDesc.size = static_cast<size_t>(StripQuadScene::kDim) * StripQuadScene::kDim * 4;
    readbackDesc.usage = static_cast<uint32_t>(BufferUsage::TransferDst);
    scene.Readback = device.CreateBuffer(readbackDesc);

    PipelineDesc pipelineDesc{};
    pipelineDesc.type = PipelineType::Graphics;
    pipelineDesc.vertexShader = CompileGlsl(kVert, shaderc_vertex_shader, "strip-quad.vert");
    pipelineDesc.pixelShader = CompileGlsl(kFrag, shaderc_fragment_shader, "strip-quad.frag");
    pipelineDesc.vertexBindings = {{0, 2 * sizeof(float), 0}};
    pipelineDesc.vertexAttributes = {{0, 0, Format::R32G32_FLOAT, 0}};
    pipelineDesc.colorAttachmentFormats = {static_cast<uint32_t>(TextureFormat::BGRA8_UNORM)};
    pipelineDesc.topology = PrimitiveTopology::TriangleStrip;
    pipelineDesc.rasterizationState.cullMode = CullModeFlagBits::None;
    pipelineDesc.depthStencilState.depthTestEnable = false;
    pipelineDesc.depthStencilState.depthWriteEnable = false;
    pipelineDesc.debugName = "MetalStripQuad";
    scene.Pipeline = device.CreatePipeline(pipelineDesc);
    return scene;
}

// Opens a pass that clears the target to red and binds the scene's pipeline, vertices and indices.
void BeginStripQuadPass(CommandList& cl, const StripQuadScene& scene)
{
    RenderPassDesc pass{};
    pass.colorTargets[0] = scene.Target;
    pass.colorTargetCount = 1;
    pass.clearColor[0] = true;
    pass.clearColorValue[0].r = 1.0f;
    pass.clearColorValue[0].a = 1.0f;
    cl.BeginRenderPass(pass);
    cl.SetPipeline(scene.Pipeline);
    cl.SetViewport(0.0f, 0.0f, static_cast<float>(StripQuadScene::kDim), static_cast<float>(StripQuadScene::kDim));
    cl.SetScissor(0, 0, StripQuadScene::kDim, StripQuadScene::kDim);
    cl.SetVertexBuffer(scene.Positions, 0);
    cl.SetIndexBuffer(scene.Indices, IndexType::Uint16);
}

void DestroyStripQuadScene(IDevice& device, const StripQuadScene& scene)
{
    device.DestroyPipeline(scene.Pipeline);
    device.DestroyBuffer(scene.Readback);
    device.DestroyBuffer(scene.Indices);
    device.DestroyBuffer(scene.Positions);
    device.DestroyTexture(scene.Target);
}
} // namespace

// A draw reads what SetPipeline and SetIndexBuffer resolved. It looks up no pipeline and no index
// buffer, so it takes no device lock.
TEST(MetalCommandList, DrawsLookUpNoPipelineAndNoIndexBuffer)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    auto& metal = static_cast<MetalDevice&>(*device);
    const StripQuadScene scene = CreateStripQuadScene(*device);
    ASSERT_TRUE(scene.Pipeline.IsValid());

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    const uint64_t beforeBinds = metal.DebugGetResourceLookupCount();
    BeginStripQuadPass(*cl, scene);
    const uint64_t beforeDraws = metal.DebugGetResourceLookupCount();
    // The positive control: the pass and the binds look up their resources.
    ASSERT_GT(beforeDraws, beforeBinds);
    constexpr uint32_t kDraws = 8;
    for (uint32_t draw = 0; draw < kDraws; ++draw)
    {
        cl->Draw(4);
        cl->DrawIndexed(4, 1);
    }
    EXPECT_EQ(metal.DebugGetResourceLookupCount() - beforeDraws, 0u)
        << kDraws << " Draw and " << kDraws << " DrawIndexed calls looked resources up again";
    cl->EndRenderPass();
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->WaitForIdle();

    DestroyStripQuadScene(*device, scene);
    device->Shutdown();
}

// A pipeline and an index buffer destroyed while a command list that set them still records: the
// next draw uses what was set. Their Metal objects stay alive until the frame slot is recycled.
TEST(MetalCommandList, ADrawAfterItsPipelineAndIndexBufferAreDestroyedDrawsWithWhatWasSet)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    StripQuadScene scene = CreateStripQuadScene(*device);
    ASSERT_TRUE(scene.Pipeline.IsValid());

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    BeginStripQuadPass(*cl, scene);
    device->DestroyPipeline(scene.Pipeline);
    device->DestroyBuffer(scene.Indices);
    scene.Pipeline = {};
    scene.Indices = {};
    cl->DrawIndexed(4, 1);
    cl->EndRenderPass();
    cl->Barrier(ResourceBarrier::CreateTextureBarrier(scene.Target, ResourceState::RenderTarget, ResourceState::CopySource));
    cl->CopyTextureToBuffer(scene.Target, scene.Readback, StripQuadScene::kDim, StripQuadScene::kDim);
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->WaitForIdle();

    const uint8_t* mapped = static_cast<const uint8_t*>(device->MapBuffer(scene.Readback));
    ASSERT_NE(mapped, nullptr);
    uint32_t greenPixels = 0;
    for (uint32_t pixel = 0; pixel < StripQuadScene::kDim * StripQuadScene::kDim; ++pixel)
    {
        const uint8_t* bgra = mapped + pixel * 4;
        greenPixels += (bgra[1] == 255u && bgra[2] == 0u) ? 1u : 0u;
    }
    EXPECT_EQ(greenPixels, StripQuadScene::kDim * StripQuadScene::kDim)
        << "no pixels: the draw was skipped; about half: it drew as a triangle list, not as the strip that was set";

    DestroyStripQuadScene(*device, scene);
    device->Shutdown();
}

// Mirrors the engine's GPU-driven chain: a compute shader writes an indexed
// indirect draw record and its count; the graphics side draws it through
// DrawIndexedIndirectCount in the same command list.
TEST(MetalSpirvPipeline, ComputeWrittenIndirectDraws)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    static const char* kComp = R"(
#version 450
layout(local_size_x = 1) in;
struct DrawCmd { uint indexCount; uint instanceCount; uint firstIndex; int vertexOffset; uint firstInstance; };
layout(set = 0, binding = 0, std430) buffer Cmds { DrawCmd cmds[]; } uCmds;
layout(set = 0, binding = 1, std430) buffer Count { uint value; } uCount;
void main()
{
    uCmds.cmds[0].indexCount = 3u;
    uCmds.cmds[0].instanceCount = 1u;
    uCmds.cmds[0].firstIndex = 0u;
    uCmds.cmds[0].vertexOffset = 0;
    uCmds.cmds[0].firstInstance = 0u;
    uCount.value = 1u;
}
)";
    static const char* kVert = R"(
#version 450
void main()
{
    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    gl_Position = vec4(p * 2.0 - 1.0, 0.5, 1.0);
}
)";
    static const char* kFrag = R"(
#version 450
layout(location = 0) out vec4 outColor;
void main() { outColor = vec4(0.0, 1.0, 0.0, 1.0); }
)";
    std::vector<uint8_t> compSpv = CompileGlsl(kComp, shaderc_compute_shader, "writecmds.comp");
    std::vector<uint8_t> vertSpv = CompileGlsl(kVert, shaderc_vertex_shader, "tri.vert");
    std::vector<uint8_t> fragSpv = CompileGlsl(kFrag, shaderc_fragment_shader, "tri.frag");
    ASSERT_FALSE(compSpv.empty());
    ASSERT_FALSE(vertSpv.empty());
    ASSERT_FALSE(fragSpv.empty());

    constexpr uint32_t kMaxDraws = 8;
    constexpr uint32_t kStride = 20; // VkDrawIndexedIndirectCommand layout
    BufferDesc cmdDesc{};
    cmdDesc.size = kMaxDraws * kStride;
    cmdDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::Indirect | BufferUsage::TransferDst);
    BufferHandle cmdBuffer = device->CreateBuffer(cmdDesc);
    BufferDesc countDesc{};
    countDesc.size = 4;
    countDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::Indirect);
    BufferHandle countBuffer = device->CreateBuffer(countDesc);
    ASSERT_TRUE(cmdBuffer.IsValid());
    ASSERT_TRUE(countBuffer.IsValid());

    const uint16_t indices[3] = {0, 1, 2};
    BufferDesc indexDesc{};
    indexDesc.size = sizeof(indices);
    indexDesc.usage = static_cast<uint32_t>(BufferUsage::Index);
    BufferHandle indexBuffer = device->CreateBuffer(indexDesc);
    ASSERT_TRUE(indexBuffer.IsValid());
    device->UpdateBuffer(indexBuffer, 0, sizeof(indices), indices);

    DescriptorSetLayoutDesc layout{};
    for (uint32_t b = 0; b < 2; ++b)
    {
        DescriptorBinding storage{};
        storage.binding = b;
        storage.type = DescriptorType::StorageBuffer;
        storage.shaderStages = kShaderStageCompute;
        layout.bindings.push_back(storage);
    }

    PipelineDesc computeDesc{};
    computeDesc.type = PipelineType::Compute;
    computeDesc.computeShader = compSpv;
    computeDesc.descriptorSetLayouts = {layout};
    computeDesc.debugName = "WriteIndirectCmds";
    PipelineHandle computePipeline = device->CreatePipeline(computeDesc);
    ASSERT_TRUE(computePipeline.IsValid());

    DescriptorSetDesc setDesc{};
    setDesc.layout = layout;
    DescriptorSetHandle set = device->CreateDescriptorSet(setDesc);
    device->UpdateStorageBufferBinding(set, 0, cmdBuffer, 0, cmdDesc.size);
    device->UpdateStorageBufferBinding(set, 1, countBuffer, 0, countDesc.size);

    constexpr uint32_t kRtDim = 16;
    TextureDesc rtDesc{};
    rtDesc.width = kRtDim;
    rtDesc.height = kRtDim;
    rtDesc.format = static_cast<uint32_t>(TextureFormat::BGRA8_UNORM);
    rtDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::TransferSrc);
    TextureHandle rt = device->CreateTexture(rtDesc);

    PipelineDesc gfxDesc{};
    gfxDesc.type = PipelineType::Graphics;
    gfxDesc.vertexShader = vertSpv;
    gfxDesc.pixelShader = fragSpv;
    gfxDesc.colorAttachmentFormats = {static_cast<uint32_t>(TextureFormat::BGRA8_UNORM)};
    gfxDesc.rasterizationState.cullMode = CullModeFlagBits::None;
    gfxDesc.depthStencilState.depthTestEnable = false;
    gfxDesc.depthStencilState.depthWriteEnable = false;
    gfxDesc.debugName = "IndirectTriangle";
    PipelineHandle gfxPipeline = device->CreatePipeline(gfxDesc);
    ASSERT_TRUE(gfxPipeline.IsValid());

    BufferDesc readbackDesc{};
    readbackDesc.size = static_cast<size_t>(kRtDim) * kRtDim * 4;
    readbackDesc.usage = static_cast<uint32_t>(BufferUsage::TransferDst);
    BufferHandle readback = device->CreateBuffer(readbackDesc);

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    cl->SetPipeline(computePipeline);
    cl->BindDescriptorSet(0, set, computePipeline);
    cl->Dispatch(1, 1, 1);
    if (MetalDeviceTestAccess::UsesMetal4(*device))
        static_cast<Metal4CommandList&>(*cl).StageBarrier(MTL::StageDispatch, MTL::StageDispatch);

    RenderPassDesc pass{};
    pass.colorTargets[0] = rt;
    pass.colorTargetCount = 1;
    pass.clearColor[0] = true;
    pass.clearColorValue[0].r = 1.0f;
    pass.clearColorValue[0].g = 0.0f;
    pass.clearColorValue[0].b = 0.0f;
    pass.clearColorValue[0].a = 1.0f;
    pass.depthTarget = INVALID_TEXTURE_HANDLE;
    pass.clearDepth = false;
    cl->BeginRenderPass(pass);
    cl->SetPipeline(gfxPipeline);
    cl->SetIndexBuffer(indexBuffer, IndexType::Uint16);
    cl->SetViewport(0.0f, 0.0f, static_cast<float>(kRtDim), static_cast<float>(kRtDim));
    cl->SetScissor(0, 0, kRtDim, kRtDim);
    cl->DrawIndexedIndirectCount(cmdBuffer, countBuffer, kMaxDraws, kStride);
    cl->EndRenderPass();
    cl->Barrier(ResourceBarrier::CreateTextureBarrier(rt, ResourceState::RenderTarget, ResourceState::CopySource));
    cl->CopyTextureToBuffer(rt, readback, kRtDim, kRtDim);
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->WaitForIdle();

    const uint8_t* mapped = static_cast<const uint8_t*>(device->MapBuffer(readback));
    ASSERT_NE(mapped, nullptr);
    const uint8_t* center = mapped + ((kRtDim / 2) * kRtDim + kRtDim / 2) * 4;
    EXPECT_EQ(center[1], 255u) << "compute-written indirect draw did not rasterize (G)";
    EXPECT_EQ(center[2], 0u) << "R";

    device->DestroyBuffer(readback);
    device->DestroyBuffer(indexBuffer);
    device->DestroyBuffer(countBuffer);
    device->DestroyBuffer(cmdBuffer);
    device->DestroyDescriptorSet(set);
    device->DestroyTexture(rt);
    device->Shutdown();
}

namespace
{

// The indirect-count tests draw one 4 x 4 pixel quad per draw record into a
// 16 x 16 target. The vertex stage places the quad at cell
// gl_VertexIndex / 4 + 8 * gl_InstanceIndex, so the set of lit cells says
// exactly which records the GPU drew, with which base vertex, first index and
// instance count.
constexpr uint32_t kCellGridDim = 4;
constexpr uint32_t kCellPixels = 4;
constexpr uint32_t kCellTargetDim = kCellGridDim * kCellPixels;
constexpr uint32_t kCellCount = kCellGridDim * kCellGridDim;
constexpr uint32_t kQuadIndexCount = 6;
constexpr uint32_t kQuadVertexCount = 4;

struct DrawRecord
{
    uint32_t IndexCount = 0;
    uint32_t InstanceCount = 0;
    uint32_t FirstIndex = 0;
    int32_t VertexOffset = 0;
    uint32_t FirstInstance = 0;
};
static_assert(sizeof(DrawRecord) == 20, "DrawRecord mirrors VkDrawIndexedIndirectCommand");

// `additive` sums 1.0 per covered draw, so a cell's value counts the draws
// that hit it.
PipelineHandle CreateCellQuadPipeline(IDevice& device, TextureFormat format, bool additive)
{
    static const char* kVert = R"(
#version 450
void main()
{
    uint cell = uint(gl_VertexIndex) / 4u + 8u * uint(gl_InstanceIndex);
    uint corner = uint(gl_VertexIndex) & 3u;
    vec2 cellOrigin = vec2(cell % 4u, cell / 4u);
    vec2 uv = (cellOrigin + vec2(corner & 1u, corner >> 1u)) / 4.0;
    gl_Position = vec4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.5, 1.0);
}
)";
    static const char* kFrag = R"(
#version 450
layout(location = 0) out vec4 outColor;
void main() { outColor = vec4(1.0, 1.0, 0.0, 1.0); }
)";
    const std::vector<uint8_t> vertSpv = CompileGlsl(kVert, shaderc_vertex_shader, "cell-quad.vert");
    const std::vector<uint8_t> fragSpv = CompileGlsl(kFrag, shaderc_fragment_shader, "cell-quad.frag");
    if (vertSpv.empty() || fragSpv.empty())
    {
        return INVALID_PIPELINE_HANDLE;
    }
    PipelineDesc desc{};
    desc.type = PipelineType::Graphics;
    desc.vertexShader = vertSpv;
    desc.pixelShader = fragSpv;
    desc.colorAttachmentFormats = {static_cast<uint32_t>(format)};
    desc.rasterizationState.cullMode = CullModeFlagBits::None;
    desc.depthStencilState.depthTestEnable = false;
    desc.depthStencilState.depthWriteEnable = false;
    if (additive)
    {
        ColorBlendAttachmentState blend{};
        blend.blendEnable = true;
        blend.dstColorBlendFactor = BlendFactor::One;
        blend.dstAlphaBlendFactor = BlendFactor::One;
        desc.colorBlendState.attachments = {blend};
    }
    desc.debugName = "IndirectCountCellQuads";
    return device.CreatePipeline(desc);
}

TextureHandle CreateCellTarget(IDevice& device, TextureFormat format)
{
    TextureDesc desc{};
    desc.width = kCellTargetDim;
    desc.height = kCellTargetDim;
    desc.format = static_cast<uint32_t>(format);
    desc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::TransferSrc);
    return device.CreateTexture(desc);
}

BufferHandle CreateCellReadback(IDevice& device, uint32_t bytesPerPixel)
{
    BufferDesc desc{};
    desc.size = static_cast<size_t>(kCellTargetDim) * kCellTargetDim * bytesPerPixel;
    desc.usage = static_cast<uint32_t>(BufferUsage::TransferDst);
    return device.CreateBuffer(desc);
}

BufferHandle CreateBufferWithData(IDevice& device, uint32_t usage, const void* data, size_t size)
{
    BufferDesc desc{};
    desc.size = size;
    desc.usage = usage;
    const BufferHandle buffer = device.CreateBuffer(desc);
    if (buffer.IsValid())
    {
        device.UpdateBuffer(buffer, 0, size, data);
    }
    return buffer;
}

void BeginCellPass(CommandList& cl, TextureHandle target, PipelineHandle pipeline, BufferHandle indexBuffer,
                   IndexType indexType)
{
    RenderPassDesc pass{};
    pass.colorTargets[0] = target;
    pass.colorTargetCount = 1;
    pass.clearColor[0] = true;
    pass.depthTarget = INVALID_TEXTURE_HANDLE;
    pass.clearDepth = false;
    cl.BeginRenderPass(pass);
    cl.SetPipeline(pipeline);
    cl.SetIndexBuffer(indexBuffer, indexType);
    cl.SetViewport(0.0f, 0.0f, static_cast<float>(kCellTargetDim), static_cast<float>(kCellTargetDim));
    cl.SetScissor(0, 0, kCellTargetDim, kCellTargetDim);
}

size_t CellCenterPixel(uint32_t cell)
{
    const uint32_t x = (cell % kCellGridDim) * kCellPixels + kCellPixels / 2;
    const uint32_t y = (cell / kCellGridDim) * kCellPixels + kCellPixels / 2;
    return static_cast<size_t>(y) * kCellTargetDim + x;
}

// Lit cells of a BGRA8 readback of a cell target, in cell order.
std::vector<uint32_t> ReadLitCells(IDevice& device, BufferHandle readback)
{
    std::vector<uint32_t> lit;
    const uint8_t* pixels = static_cast<const uint8_t*>(device.MapBuffer(readback));
    if (pixels == nullptr)
    {
        ADD_FAILURE() << "readback did not map";
        return lit;
    }
    for (uint32_t cell = 0; cell < kCellCount; ++cell)
    {
        if (pixels[CellCenterPixel(cell) * 4 + 1] == 255u)
        {
            lit.push_back(cell);
        }
    }
    device.UnmapBuffer(readback);
    return lit;
}

// Draws per cell from an R16_FLOAT readback of an additive cell target.
std::vector<uint32_t> ReadCellDrawCounts(IDevice& device, BufferHandle readback)
{
    std::vector<uint32_t> counts;
    const uint16_t* pixels = static_cast<const uint16_t*>(device.MapBuffer(readback));
    if (pixels == nullptr)
    {
        ADD_FAILURE() << "readback did not map";
        return counts;
    }
    for (uint32_t cell = 0; cell < kCellCount; ++cell)
    {
        counts.push_back(static_cast<uint32_t>(GameEngine::Mathematics::HalfToFloat(pixels[CellCenterPixel(cell)])));
    }
    device.UnmapBuffer(readback);
    return counts;
}

std::vector<uint32_t> CellRange(uint32_t first, uint32_t count)
{
    std::vector<uint32_t> cells(count);
    for (uint32_t i = 0; i < count; ++i)
    {
        cells[i] = first + i;
    }
    return cells;
}

} // namespace

// An indirect-count draw reads the pipeline and the index buffer that SetPipeline and SetIndexBuffer
// resolved. It looks up only its record buffer and its count buffer, once each.
TEST(MetalCommandList, IndirectCountDrawsLookUpOnlyTheirRecordAndCountBuffers)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    auto& metal = static_cast<MetalDevice&>(*device);
    const StripQuadScene scene = CreateStripQuadScene(*device);
    ASSERT_TRUE(scene.Pipeline.IsValid());
    const DrawRecord record{4u, 1u, 0u, 0, 0u};
    const uint32_t drawCount = 1u;
    const BufferHandle recordBuffer = CreateBufferWithData(
        *device, static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::Indirect), &record, sizeof(record));
    const BufferHandle countBuffer = CreateBufferWithData(
        *device, static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::Indirect), &drawCount, sizeof(drawCount));
    ASSERT_TRUE(recordBuffer.IsValid());
    ASSERT_TRUE(countBuffer.IsValid());

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    const uint64_t beforeBinds = metal.DebugGetResourceLookupCount();
    BeginStripQuadPass(*cl, scene);
    const uint64_t beforeDraws = metal.DebugGetResourceLookupCount();
    // The positive control: the pass and the binds look up their resources.
    ASSERT_GT(beforeDraws, beforeBinds);
    constexpr uint32_t kDraws = 8;
    for (uint32_t draw = 0; draw < kDraws; ++draw)
    {
        cl->DrawIndexedIndirectCount(recordBuffer, countBuffer, 1, sizeof(DrawRecord));
    }
    EXPECT_EQ(metal.DebugGetResourceLookupCount() - beforeDraws, 2u * kDraws)
        << kDraws << " DrawIndexedIndirectCount calls: 2 lookups a call (records, count) expected";
    cl->EndRenderPass();
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->WaitForIdle();

    device->DestroyBuffer(countBuffer);
    device->DestroyBuffer(recordBuffer);
    DestroyStripQuadScene(*device, scene);
    device->Shutdown();
}

// A pipeline and an index buffer destroyed while a command list that set them still records: the
// next indirect-count draw uses what was set, as a plain draw does.
TEST(MetalCommandList, AnIndirectCountDrawAfterItsPipelineAndIndexBufferAreDestroyedDrawsWithWhatWasSet)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    StripQuadScene scene = CreateStripQuadScene(*device);
    ASSERT_TRUE(scene.Pipeline.IsValid());
    const DrawRecord record{4u, 1u, 0u, 0, 0u};
    const uint32_t drawCount = 1u;
    const BufferHandle recordBuffer = CreateBufferWithData(
        *device, static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::Indirect), &record, sizeof(record));
    const BufferHandle countBuffer = CreateBufferWithData(
        *device, static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::Indirect), &drawCount, sizeof(drawCount));
    ASSERT_TRUE(recordBuffer.IsValid());
    ASSERT_TRUE(countBuffer.IsValid());

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    BeginStripQuadPass(*cl, scene);
    device->DestroyPipeline(scene.Pipeline);
    device->DestroyBuffer(scene.Indices);
    scene.Pipeline = {};
    scene.Indices = {};
    cl->DrawIndexedIndirectCount(recordBuffer, countBuffer, 1, sizeof(DrawRecord));
    cl->EndRenderPass();
    cl->Barrier(ResourceBarrier::CreateTextureBarrier(scene.Target, ResourceState::RenderTarget, ResourceState::CopySource));
    cl->CopyTextureToBuffer(scene.Target, scene.Readback, StripQuadScene::kDim, StripQuadScene::kDim);
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->WaitForIdle();

    const uint8_t* mapped = static_cast<const uint8_t*>(device->MapBuffer(scene.Readback));
    ASSERT_NE(mapped, nullptr);
    uint32_t greenPixels = 0;
    for (uint32_t pixel = 0; pixel < StripQuadScene::kDim * StripQuadScene::kDim; ++pixel)
    {
        const uint8_t* bgra = mapped + pixel * 4;
        greenPixels += (bgra[1] == 255u && bgra[2] == 0u) ? 1u : 0u;
    }
    device->UnmapBuffer(scene.Readback);
    EXPECT_EQ(greenPixels, StripQuadScene::kDim * StripQuadScene::kDim)
        << "no pixels: the draw was skipped; about half: it drew as a triangle list, not as the strip that was set";

    device->DestroyBuffer(countBuffer);
    device->DestroyBuffer(recordBuffer);
    DestroyStripQuadScene(*device, scene);
    device->Shutdown();
}

// The GPU-written count decides how many records a DrawIndexedIndirectCount
// draws: every record in the buffer is a valid, visible draw, so drawing more
// than min(count, maxDrawCount) of them lights extra cells. Counts are written
// by a compute pass in the same command list, the way the culling pass writes
// them, and each count is drawn in its own render pass of that command list.
TEST(MetalCommandList, DrawIndexedIndirectCountDrawsExactlyTheCountedRecords)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    constexpr uint32_t kMaxDrawCount = 8;
    constexpr uint32_t kStride = sizeof(DrawRecord);
    // One count per pass: none, one, part, all, and more than maxDrawCount.
    constexpr uint32_t kCounts[] = {0u, 1u, 5u, 8u, 12u};
    constexpr uint32_t kPassCount = static_cast<uint32_t>(std::size(kCounts));

    std::vector<DrawRecord> records(kMaxDrawCount);
    for (uint32_t i = 0; i < kMaxDrawCount; ++i)
    {
        records[i] = DrawRecord{kQuadIndexCount, 1u, 0u, static_cast<int32_t>(kQuadVertexCount * i), 0u};
    }
    const uint16_t quadIndices[kQuadIndexCount] = {0, 1, 2, 1, 3, 2};
    const BufferHandle recordBuffer = CreateBufferWithData(
        *device, static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::Indirect), records.data(),
        records.size() * sizeof(DrawRecord));
    const BufferHandle indexBuffer = CreateBufferWithData(
        *device, static_cast<uint32_t>(BufferUsage::Index), quadIndices, sizeof(quadIndices));
    BufferDesc countDesc{};
    countDesc.size = sizeof(kCounts);
    countDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::Indirect);
    const BufferHandle countBuffer = device->CreateBuffer(countDesc);
    ASSERT_TRUE(recordBuffer.IsValid());
    ASSERT_TRUE(indexBuffer.IsValid());
    ASSERT_TRUE(countBuffer.IsValid());

    static const char* kWriteCounts = R"(
#version 450
layout(local_size_x = 5) in;
layout(set = 0, binding = 0, std430) buffer Counts { uint values[]; } uCounts;
const uint kCounts[5] = uint[5](0u, 1u, 5u, 8u, 12u);
void main() { uCounts.values[gl_LocalInvocationIndex] = kCounts[gl_LocalInvocationIndex]; }
)";
    const std::vector<uint8_t> compSpv = CompileGlsl(kWriteCounts, shaderc_compute_shader, "write-counts.comp");
    ASSERT_FALSE(compSpv.empty());
    DescriptorSetLayoutDesc layout{};
    DescriptorBinding storage{};
    storage.binding = 0;
    storage.type = DescriptorType::StorageBuffer;
    storage.shaderStages = kShaderStageCompute;
    layout.bindings.push_back(storage);
    PipelineDesc computeDesc{};
    computeDesc.type = PipelineType::Compute;
    computeDesc.computeShader = compSpv;
    computeDesc.descriptorSetLayouts = {layout};
    computeDesc.debugName = "WriteIndirectCounts";
    const PipelineHandle computePipeline = device->CreatePipeline(computeDesc);
    ASSERT_TRUE(computePipeline.IsValid());
    DescriptorSetDesc setDesc{};
    setDesc.layout = layout;
    const DescriptorSetHandle set = device->CreateDescriptorSet(setDesc);
    device->UpdateStorageBufferBinding(set, 0, countBuffer, 0, countDesc.size);

    const PipelineHandle pipeline = CreateCellQuadPipeline(*device, TextureFormat::BGRA8_UNORM, /*additive=*/false);
    ASSERT_TRUE(pipeline.IsValid());
    std::vector<TextureHandle> targets;
    std::vector<BufferHandle> readbacks;
    for (uint32_t pass = 0; pass < kPassCount; ++pass)
    {
        targets.push_back(CreateCellTarget(*device, TextureFormat::BGRA8_UNORM));
        readbacks.push_back(CreateCellReadback(*device, 4));
        ASSERT_TRUE(targets.back().IsValid());
        ASSERT_TRUE(readbacks.back().IsValid());
    }

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    cl->SetPipeline(computePipeline);
    cl->BindDescriptorSet(0, set, computePipeline);
    cl->Dispatch(1, 1, 1);
    for (uint32_t pass = 0; pass < kPassCount; ++pass)
    {
        BeginCellPass(*cl, targets[pass], pipeline, indexBuffer, IndexType::Uint16);
        cl->DrawIndexedIndirectCount(recordBuffer, countBuffer, kMaxDrawCount, kStride, 0,
                                     static_cast<size_t>(pass) * sizeof(uint32_t));
        cl->EndRenderPass();
    }
    for (uint32_t pass = 0; pass < kPassCount; ++pass)
    {
        cl->Barrier(
            ResourceBarrier::CreateTextureBarrier(targets[pass], ResourceState::RenderTarget, ResourceState::CopySource));
        cl->CopyTextureToBuffer(targets[pass], readbacks[pass], kCellTargetDim, kCellTargetDim);
    }
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->WaitForIdle();

    for (uint32_t pass = 0; pass < kPassCount; ++pass)
    {
        EXPECT_EQ(ReadLitCells(*device, readbacks[pass]), CellRange(0u, std::min(kCounts[pass], kMaxDrawCount)))
            << "count " << kCounts[pass] << " with maxDrawCount " << kMaxDrawCount;
    }

    for (uint32_t pass = 0; pass < kPassCount; ++pass)
    {
        device->DestroyBuffer(readbacks[pass]);
        device->DestroyTexture(targets[pass]);
    }
    device->DestroyDescriptorSet(set);
    device->DestroyBuffer(countBuffer);
    device->DestroyBuffer(indexBuffer);
    device->DestroyBuffer(recordBuffer);
    device->Shutdown();
}

// Each counted record draws with its own index count, first index, vertex
// offset, instance count and first instance, read at the call's byte offset
// and stride, from a 32-bit index buffer; two calls in one pass read their own
// counts.
TEST(MetalCommandList, DrawIndexedIndirectCountDrawsEachRecordWithItsOwnArguments)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    // Padded records at a non-zero offset. Record j draws vertices
    // 4j .. 4j + 3 (cell j) through the second quad of the index buffer: an even
    // record as instances 0 and 1 (cells j and j + 8), an odd one as instance 1
    // alone (cell j + 8). The first quad's indices point at cell 15, which only
    // a draw that ignored firstIndex would light.
    constexpr uint32_t kStride = 24;
    constexpr size_t kFirstRecordOffset = 2 * kStride;
    constexpr uint32_t kRecordCount = 8;
    constexpr uint32_t kMaxDrawCount = 4;
    std::vector<uint8_t> recordBytes(kFirstRecordOffset + kRecordCount * kStride, 0xA5);
    for (uint32_t j = 0; j < kRecordCount; ++j)
    {
        const bool odd = (j % 2u) != 0u;
        const DrawRecord record{kQuadIndexCount, odd ? 1u : 2u, kQuadIndexCount,
                                static_cast<int32_t>(kQuadVertexCount * j), odd ? 1u : 0u};
        std::memcpy(recordBytes.data() + kFirstRecordOffset + j * kStride, &record, sizeof(record));
    }
    const uint32_t quadIndices[2 * kQuadIndexCount] = {60, 61, 62, 61, 63, 62, 0, 1, 2, 1, 3, 2};
    const uint32_t counts[2] = {3u, 1u};
    const BufferHandle recordBuffer = CreateBufferWithData(
        *device, static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::Indirect), recordBytes.data(),
        recordBytes.size());
    const BufferHandle indexBuffer = CreateBufferWithData(
        *device, static_cast<uint32_t>(BufferUsage::Index), quadIndices, sizeof(quadIndices));
    const BufferHandle countBuffer = CreateBufferWithData(
        *device, static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::Indirect), counts, sizeof(counts));
    ASSERT_TRUE(recordBuffer.IsValid());
    ASSERT_TRUE(indexBuffer.IsValid());
    ASSERT_TRUE(countBuffer.IsValid());

    const PipelineHandle pipeline = CreateCellQuadPipeline(*device, TextureFormat::BGRA8_UNORM, /*additive=*/false);
    ASSERT_TRUE(pipeline.IsValid());
    const TextureHandle target = CreateCellTarget(*device, TextureFormat::BGRA8_UNORM);
    const BufferHandle readback = CreateCellReadback(*device, 4);
    ASSERT_TRUE(target.IsValid());
    ASSERT_TRUE(readback.IsValid());

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    BeginCellPass(*cl, target, pipeline, indexBuffer, IndexType::Uint32);
    // Records 0..3 with count 3 (cells 0, 8; 9; 2, 10), then records 4..7 with
    // count 1 (cells 4, 12).
    cl->DrawIndexedIndirectCount(recordBuffer, countBuffer, kMaxDrawCount, kStride, kFirstRecordOffset, 0);
    cl->DrawIndexedIndirectCount(recordBuffer, countBuffer, kMaxDrawCount, kStride,
                                 kFirstRecordOffset + kMaxDrawCount * kStride, sizeof(uint32_t));
    cl->EndRenderPass();
    cl->Barrier(ResourceBarrier::CreateTextureBarrier(target, ResourceState::RenderTarget, ResourceState::CopySource));
    cl->CopyTextureToBuffer(target, readback, kCellTargetDim, kCellTargetDim);
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->WaitForIdle();

    EXPECT_EQ(ReadLitCells(*device, readback), (std::vector<uint32_t>{0u, 2u, 4u, 8u, 9u, 10u, 12u}));

    device->DestroyBuffer(readback);
    device->DestroyTexture(target);
    device->DestroyBuffer(countBuffer);
    device->DestroyBuffer(indexBuffer);
    device->DestroyBuffer(recordBuffer);
    device->Shutdown();
}

TEST(MetalCommandList, ConstantIndirectCountDrawsTheOffsetRecordWithoutCountTranslation)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device || MetalDeviceTestAccess::UsesMetal4(*device))
    {
        GTEST_SKIP() << "Requires the Metal 3 command path (GE_METAL_DISABLE_METAL4=1)";
    }
    MetalDeviceTestAccess::DisableIndirectCount(static_cast<MetalDevice&>(*device));

    constexpr uint32_t kExpectedCell = 4;
    constexpr uint32_t kDrawCount = 1;
    const DrawRecord records[] = {
        {kQuadIndexCount, 1, 0, 0, 0},
        {kQuadIndexCount, 1, 0, static_cast<int32_t>(kExpectedCell * kQuadVertexCount), 0},
    };
    const uint32_t indices[kQuadIndexCount] = {0, 1, 2, 1, 3, 2};
    const auto indirectUsage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::Indirect);
    const BufferHandle arguments = CreateBufferWithData(*device, indirectUsage, records, sizeof(records));
    const BufferHandle count = CreateBufferWithData(*device, indirectUsage, &kDrawCount, sizeof(kDrawCount));
    const BufferHandle indexBuffer = CreateBufferWithData(
        *device, static_cast<uint32_t>(BufferUsage::Index), indices, sizeof(indices));
    const PipelineHandle pipeline = CreateCellQuadPipeline(*device, TextureFormat::BGRA8_UNORM, /*additive=*/false);
    const TextureHandle target = CreateCellTarget(*device, TextureFormat::BGRA8_UNORM);
    const BufferHandle readback = CreateCellReadback(*device, 4);
    ASSERT_TRUE(arguments.IsValid());
    ASSERT_TRUE(count.IsValid());
    ASSERT_TRUE(indexBuffer.IsValid());
    ASSERT_TRUE(pipeline.IsValid());
    ASSERT_TRUE(target.IsValid());
    ASSERT_TRUE(readback.IsValid());

    auto commands = device->CreateCommandList(IDevice::QueueType::Graphics);
    commands->Begin();
    BeginCellPass(*commands, target, pipeline, indexBuffer, IndexType::Uint32);
    commands->DrawIndexedIndirectWithConstantCount(arguments, count, kDrawCount, sizeof(DrawRecord), sizeof(DrawRecord));
    commands->EndRenderPass();
    commands->Barrier(ResourceBarrier::CreateTextureBarrier(target, ResourceState::RenderTarget, ResourceState::CopySource));
    commands->CopyTextureToBuffer(target, readback, kCellTargetDim, kCellTargetDim);
    commands->End();
    device->ExecuteCommandLists({commands.get()});
    device->WaitForIdle();
    EXPECT_EQ(ReadLitCells(*device, readback), (std::vector<uint32_t>{kExpectedCell}));

    device->DestroyBuffer(readback);
    device->DestroyTexture(target);
    device->DestroyBuffer(count);
    device->DestroyBuffer(indexBuffer);
    device->DestroyBuffer(arguments);
    device->Shutdown();
}

// A call whose maxDrawCount spans several indirect command pages still draws
// exactly min(count, maxDrawCount) records, each once: record i adds 1.0 to
// cell i % 16, so every cell must hold exactly its share of the count.
TEST(MetalCommandList, DrawIndexedIndirectCountDrawsEachCountedRecordOnceAcrossLargeCalls)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    constexpr uint32_t kMaxDrawCount = 20000;
    constexpr uint32_t kCounts[] = {2041u, 16417u, 25000u};
    constexpr uint32_t kPassCount = static_cast<uint32_t>(std::size(kCounts));
    constexpr uint32_t kHalfBytes = 2;

    std::vector<DrawRecord> records(kMaxDrawCount);
    for (uint32_t i = 0; i < kMaxDrawCount; ++i)
    {
        records[i] = DrawRecord{kQuadIndexCount, 1u, 0u, static_cast<int32_t>(kQuadVertexCount * (i % kCellCount)), 0u};
    }
    const uint16_t quadIndices[kQuadIndexCount] = {0, 1, 2, 1, 3, 2};
    const BufferHandle recordBuffer = CreateBufferWithData(
        *device, static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::Indirect), records.data(),
        records.size() * sizeof(DrawRecord));
    const BufferHandle indexBuffer = CreateBufferWithData(
        *device, static_cast<uint32_t>(BufferUsage::Index), quadIndices, sizeof(quadIndices));
    const BufferHandle countBuffer = CreateBufferWithData(
        *device, static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::Indirect), kCounts, sizeof(kCounts));
    ASSERT_TRUE(recordBuffer.IsValid());
    ASSERT_TRUE(indexBuffer.IsValid());
    ASSERT_TRUE(countBuffer.IsValid());

    const PipelineHandle pipeline = CreateCellQuadPipeline(*device, TextureFormat::R16_FLOAT, /*additive=*/true);
    ASSERT_TRUE(pipeline.IsValid());
    std::vector<TextureHandle> targets;
    std::vector<BufferHandle> readbacks;
    for (uint32_t pass = 0; pass < kPassCount; ++pass)
    {
        targets.push_back(CreateCellTarget(*device, TextureFormat::R16_FLOAT));
        readbacks.push_back(CreateCellReadback(*device, kHalfBytes));
        ASSERT_TRUE(targets.back().IsValid());
        ASSERT_TRUE(readbacks.back().IsValid());
    }

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    for (uint32_t pass = 0; pass < kPassCount; ++pass)
    {
        BeginCellPass(*cl, targets[pass], pipeline, indexBuffer, IndexType::Uint16);
        cl->DrawIndexedIndirectCount(recordBuffer, countBuffer, kMaxDrawCount, sizeof(DrawRecord), 0,
                                     static_cast<size_t>(pass) * sizeof(uint32_t));
        cl->EndRenderPass();
    }
    for (uint32_t pass = 0; pass < kPassCount; ++pass)
    {
        cl->Barrier(
            ResourceBarrier::CreateTextureBarrier(targets[pass], ResourceState::RenderTarget, ResourceState::CopySource));
        cl->CopyTextureToBuffer(targets[pass], readbacks[pass], kCellTargetDim, kCellTargetDim);
    }
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->WaitForIdle();

    for (uint32_t pass = 0; pass < kPassCount; ++pass)
    {
        const uint32_t drawn = std::min(kCounts[pass], kMaxDrawCount);
        std::vector<uint32_t> expected(kCellCount);
        for (uint32_t cell = 0; cell < kCellCount; ++cell)
        {
            expected[cell] = drawn / kCellCount + (cell < drawn % kCellCount ? 1u : 0u);
        }
        EXPECT_EQ(ReadCellDrawCounts(*device, readbacks[pass]), expected)
            << "count " << kCounts[pass] << " with maxDrawCount " << kMaxDrawCount;
    }

    for (uint32_t pass = 0; pass < kPassCount; ++pass)
    {
        device->DestroyBuffer(readbacks[pass]);
        device->DestroyTexture(targets[pass]);
    }
    device->DestroyBuffer(countBuffer);
    device->DestroyBuffer(indexBuffer);
    device->DestroyBuffer(recordBuffer);
    device->Shutdown();
}

namespace
{

// What one frame of indirect-count draws showed while the arena pages were
// limited: the draws per cell, the device's skipped-draw count delta and the
// log lines of the frame.
struct LimitedPagesFrame
{
    std::vector<uint32_t> CellDrawCounts;
    uint64_t SkippedDraws = 0;
    size_t AllocationErrors = 0;
    std::vector<std::string> SkipWarnings;
};

// One render pass of `drawCount` DrawIndexedIndirectCount calls, each over the same `maxDrawCount` records
// with a GPU count of `count`. Record i lights cell i % kCellCount. The frame ends with FinalizeFrame, so the
// device's frame report runs inside the log capture.
LimitedPagesFrame DrawFrameWithPageLimits(IDevice& device, const MetalIndirectCountResources::PageLimits& limits,
                                          uint32_t drawCount, uint32_t maxDrawCount, uint32_t count)
{
    LimitedPagesFrame frame;
    std::vector<DrawRecord> records(maxDrawCount);
    for (uint32_t i = 0; i < maxDrawCount; ++i)
    {
        records[i] = DrawRecord{kQuadIndexCount, 1u, 0u, static_cast<int32_t>(kQuadVertexCount * (i % kCellCount)), 0u};
    }
    const uint16_t quadIndices[kQuadIndexCount] = {0, 1, 2, 1, 3, 2};
    const BufferHandle recordBuffer = CreateBufferWithData(
        device, static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::Indirect), records.data(),
        records.size() * sizeof(DrawRecord));
    const BufferHandle indexBuffer =
        CreateBufferWithData(device, static_cast<uint32_t>(BufferUsage::Index), quadIndices, sizeof(quadIndices));
    const BufferHandle countBuffer = CreateBufferWithData(
        device, static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::Indirect), &count, sizeof(count));
    const PipelineHandle pipeline = CreateCellQuadPipeline(device, TextureFormat::R16_FLOAT, /*additive=*/true);
    const TextureHandle target = CreateCellTarget(device, TextureFormat::R16_FLOAT);
    const BufferHandle readback = CreateCellReadback(device, /*bytesPerPixel=*/2);
    if (!recordBuffer.IsValid() || !indexBuffer.IsValid() || !countBuffer.IsValid() || !pipeline.IsValid() ||
        !target.IsValid() || !readback.IsValid())
    {
        ADD_FAILURE() << "test resources were not created";
        return frame;
    }

    MetalIndirectCountResources& resources = *static_cast<MetalDevice&>(device).GetIndirectCountResources();
    resources.SetPageLimitsForTests(limits);
    std::vector<std::string> lines;
    {
        GameEngine::TestLog::ScopedLogCapture capture(&lines, Logger::LogLevel::Warning);
        const uint64_t skippedBefore = device.GetSkippedIndirectDrawCount();
        EXPECT_TRUE(device.BeginFrame());
        auto cl = device.CreateCommandList(IDevice::QueueType::Graphics);
        cl->Begin();
        BeginCellPass(*cl, target, pipeline, indexBuffer, IndexType::Uint16);
        for (uint32_t draw = 0; draw < drawCount; ++draw)
        {
            cl->DrawIndexedIndirectCount(recordBuffer, countBuffer, maxDrawCount, sizeof(DrawRecord), 0, 0);
        }
        cl->EndRenderPass();
        cl->Barrier(ResourceBarrier::CreateTextureBarrier(target, ResourceState::RenderTarget, ResourceState::CopySource));
        cl->CopyTextureToBuffer(target, readback, kCellTargetDim, kCellTargetDim);
        cl->End();
        device.ExecuteCommandLists({cl.get()});
        device.WaitForIdle();
        device.FinalizeFrame();
        Logger::Log::Flush();
        frame.SkippedDraws = device.GetSkippedIndirectDrawCount() - skippedBefore;
    }
    resources.SetPageLimitsForTests({});
    for (const std::string& line : lines)
    {
        if (line.find("allocation failed") != std::string::npos)
        {
            ++frame.AllocationErrors;
        }
        if (line.find("indirect-count draws were skipped") != std::string::npos)
        {
            frame.SkipWarnings.push_back(line);
        }
    }
    frame.CellDrawCounts = ReadCellDrawCounts(device, readback);

    device.DestroyBuffer(readback);
    device.DestroyTexture(target);
    device.DestroyBuffer(countBuffer);
    device.DestroyBuffer(indexBuffer);
    device.DestroyBuffer(recordBuffer);
    return frame;
}

// Draws per cell when the first `drawn` records of the cell pattern are drawn.
std::vector<uint32_t> CellDrawCountsOfFirstRecords(uint32_t drawn)
{
    std::vector<uint32_t> counts(kCellCount);
    for (uint32_t cell = 0; cell < kCellCount; ++cell)
    {
        counts[cell] = drawn / kCellCount + (cell < drawn % kCellCount ? 1u : 0u);
    }
    return counts;
}

bool WarningNames(const std::vector<std::string>& warnings, uint64_t draws, uint64_t recordSlots)
{
    return warnings.size() == 1 &&
           warnings[0].find(std::to_string(draws) + " indirect-count draws") != std::string::npos &&
           warnings[0].find(std::to_string(recordSlots) + " record slots") != std::string::npos;
}

} // namespace

// Metal refuses a second command page while a draw of 5000 records is encoded: the first page's 2040 records
// still draw, the rest of that draw and the whole next draw are skipped and counted, and the refusal is not
// tried again in the pass. A later frame with memory draws everything.
TEST(MetalCommandList, DrawIndexedIndirectCountCountsDrawsSkippedWhenACommandPageIsRefused)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    constexpr uint32_t kMaxDrawCount = 5000;
    constexpr uint32_t kCount = 4500;
    constexpr uint32_t kCommandPageCapacity = 2040;

    const LimitedPagesFrame refused =
        DrawFrameWithPageLimits(*device, {.CommandPages = 1}, /*drawCount=*/2, kMaxDrawCount, kCount);
    EXPECT_EQ(refused.CellDrawCounts, CellDrawCountsOfFirstRecords(kCommandPageCapacity));
    EXPECT_EQ(refused.SkippedDraws, 2u);
    EXPECT_EQ(refused.AllocationErrors, 1u) << "the refused page is tried once in the pass";
    EXPECT_TRUE(WarningNames(refused.SkipWarnings, 2, (kMaxDrawCount - kCommandPageCapacity) + kMaxDrawCount))
        << refused.SkipWarnings.size() << " warnings: " << (refused.SkipWarnings.empty() ? "" : refused.SkipWarnings[0]);

    const LimitedPagesFrame next = DrawFrameWithPageLimits(*device, {}, /*drawCount=*/1, kMaxDrawCount, kCount);
    EXPECT_EQ(next.CellDrawCounts, CellDrawCountsOfFirstRecords(kCount));
    EXPECT_EQ(next.SkippedDraws, 0u);
    EXPECT_EQ(next.AllocationErrors, 0u);
    EXPECT_TRUE(next.SkipWarnings.empty());
    device->Shutdown();
}

// Metal refuses the upload page for the pass's segment table when the pass closes: no draw of the pass runs,
// and every one is counted. The execution ranges of 800 one-record draws take 12800 bytes of the first 64 KiB
// upload page, so the 57600-byte table needs a second page.
TEST(MetalCommandList, DrawIndexedIndirectCountCountsThePassWhenItsSegmentTableIsRefused)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    constexpr uint32_t kDrawCount = 800;

    const LimitedPagesFrame refused =
        DrawFrameWithPageLimits(*device, {.UploadPages = 1}, kDrawCount, /*maxDrawCount=*/1, /*count=*/1);
    EXPECT_EQ(refused.CellDrawCounts, std::vector<uint32_t>(kCellCount, 0u));
    EXPECT_EQ(refused.SkippedDraws, kDrawCount);
    EXPECT_EQ(refused.AllocationErrors, 1u);
    EXPECT_TRUE(WarningNames(refused.SkipWarnings, kDrawCount, kDrawCount))
        << refused.SkipWarnings.size() << " warnings: " << (refused.SkipWarnings.empty() ? "" : refused.SkipWarnings[0]);
    device->Shutdown();
}

// Metal refuses the first upload page, so the pass gets no translation: every
// draw of the pass is skipped whole and counted.
TEST(MetalCommandList, DrawIndexedIndirectCountCountsThePassWhenItsTranslationIsRefused)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    constexpr uint32_t kMaxDrawCount = 5000;

    const LimitedPagesFrame refused =
        DrawFrameWithPageLimits(*device, {.UploadPages = 0}, /*drawCount=*/2, kMaxDrawCount, /*count=*/4500);
    EXPECT_EQ(refused.CellDrawCounts, std::vector<uint32_t>(kCellCount, 0u));
    EXPECT_EQ(refused.SkippedDraws, 2u);
    EXPECT_EQ(refused.AllocationErrors, 1u);
    EXPECT_TRUE(WarningNames(refused.SkipWarnings, 2, 2 * kMaxDrawCount))
        << refused.SkipWarnings.size() << " warnings: " << (refused.SkipWarnings.empty() ? "" : refused.SkipWarnings[0]);
    device->Shutdown();
}

// Metal refuses a second upload page while the pass encodes execution ranges: 4094 ranges of one-record draws
// fill the first 64 KiB page. The draw with no range and each later draw are skipped and counted, with no new
// page tried. The segment table is then refused too, so the whole pass is counted.
TEST(MetalCommandList, DrawIndexedIndirectCountCountsDrawsSkippedWhenAnExecutionRangeIsRefused)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    constexpr uint32_t kDrawCount = 4200;

    const LimitedPagesFrame refused =
        DrawFrameWithPageLimits(*device, {.UploadPages = 1}, kDrawCount, /*maxDrawCount=*/1, /*count=*/1);
    EXPECT_EQ(refused.CellDrawCounts, std::vector<uint32_t>(kCellCount, 0u));
    EXPECT_EQ(refused.SkippedDraws, kDrawCount);
    EXPECT_EQ(refused.AllocationErrors, 1u) << "the refused page is tried once in the pass";
    EXPECT_TRUE(WarningNames(refused.SkipWarnings, kDrawCount, kDrawCount))
        << refused.SkipWarnings.size() << " warnings: " << (refused.SkipWarnings.empty() ? "" : refused.SkipWarnings[0]);
    device->Shutdown();
}

// A count written through a buffer device address, which the hazard tracker
// does not see, is still the one the draw uses: the compute pass spins before
// it writes, so a draw that is not ordered behind it reads the stale count.
TEST(MetalCommandList, DrawIndexedIndirectCountReadsACountWrittenThroughADeviceAddress)
{
    const NS::SharedPtr<NS::AutoreleasePool> autoreleasePool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    constexpr uint32_t kMaxDrawCount = 8;
    constexpr uint32_t kCount = 5;
    constexpr uint32_t kProducerDispatchCount = 10;
    constexpr uint32_t kSpinIterations = 200'000;

    std::vector<DrawRecord> records(kMaxDrawCount);
    for (uint32_t i = 0; i < kMaxDrawCount; ++i)
    {
        records[i] = DrawRecord{kQuadIndexCount, 1u, 0u, static_cast<int32_t>(kQuadVertexCount * i), 0u};
    }
    const uint16_t quadIndices[kQuadIndexCount] = {0, 1, 2, 1, 3, 2};
    const uint32_t staleCount = 0;
    const BufferHandle recordBuffer = CreateBufferWithData(
        *device, static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::Indirect), records.data(),
        records.size() * sizeof(DrawRecord));
    const BufferHandle indexBuffer = CreateBufferWithData(
        *device, static_cast<uint32_t>(BufferUsage::Index), quadIndices, sizeof(quadIndices));
    const BufferHandle countBuffer = CreateBufferWithData(
        *device,
        static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::Indirect | BufferUsage::ShaderDeviceAddress),
        &staleCount, sizeof(staleCount));
    ASSERT_TRUE(recordBuffer.IsValid());
    ASSERT_TRUE(indexBuffer.IsValid());
    ASSERT_TRUE(countBuffer.IsValid());

    // The count store depends on the spin (through a zero mask from the push
    // constants), so neither the loop nor the store's place after it can be
    // optimised away.
    static const char* kWriteCount = R"(
#version 450
#extension GL_EXT_buffer_reference : require
layout(local_size_x = 1) in;
layout(buffer_reference, std430, buffer_reference_align = 4) buffer CountRef { uint value; };
layout(push_constant) uniform Push { CountRef countRef; uint spinIterations; uint count; uint zero; } uPush;
void main()
{
    uint state = 1u;
    for (uint i = 0u; i < uPush.spinIterations; ++i)
    {
        state = state * 1664525u + 1013904223u;
    }
    uPush.countRef.value = uPush.count + (state & uPush.zero);
}
)";
    struct CountWriterConstants
    {
        uint64_t CountAddress = 0;
        uint32_t SpinIterations = 0;
        uint32_t Count = 0;
        uint32_t Zero = 0;
    };
    const std::vector<uint8_t> compSpv = CompileGlsl(kWriteCount, shaderc_compute_shader, "write-count-bda.comp");
    ASSERT_FALSE(compSpv.empty());
    PipelineDesc computeDesc{};
    computeDesc.type = PipelineType::Compute;
    computeDesc.computeShader = compSpv;
    computeDesc.pushConstantSize = sizeof(CountWriterConstants);
    computeDesc.pushConstantStagesMask = kShaderStageCompute;
    computeDesc.debugName = "WriteIndirectCountThroughDeviceAddress";
    const PipelineHandle computePipeline = device->CreatePipeline(computeDesc);
    ASSERT_TRUE(computePipeline.IsValid());
    CountWriterConstants constants{};
    constants.CountAddress = device->GetBufferDeviceAddress(countBuffer);
    constants.SpinIterations = kSpinIterations;
    ASSERT_NE(constants.CountAddress, 0u);

    const PipelineHandle pipeline = CreateCellQuadPipeline(*device, TextureFormat::BGRA8_UNORM, /*additive=*/false);
    ASSERT_TRUE(pipeline.IsValid());
    const TextureHandle target = CreateCellTarget(*device, TextureFormat::BGRA8_UNORM);
    const BufferHandle readback = CreateCellReadback(*device, 4);
    ASSERT_TRUE(target.IsValid());
    ASSERT_TRUE(readback.IsValid());

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    cl->SetPipeline(computePipeline);
    // Limit the work in each dispatch. Publish the draw count from the last one.
    for (uint32_t dispatchIndex = 0; dispatchIndex < kProducerDispatchCount; ++dispatchIndex)
    {
        constants.Count = dispatchIndex + 1 == kProducerDispatchCount ? kCount : staleCount;
        cl->SetConstants(0, sizeof(constants), &constants);
        cl->Dispatch(1, 1, 1);
        // Each dispatch writes the count after the one before it.
        cl->Barrier(
            ResourceBarrier::CreateBufferBarrier(countBuffer, ResourceState::UnorderedAccess, ResourceState::UnorderedAccess));
    }
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(countBuffer, ResourceState::UnorderedAccess, ResourceState::IndirectArgs));
    BeginCellPass(*cl, target, pipeline, indexBuffer, IndexType::Uint16);
    cl->DrawIndexedIndirectCount(recordBuffer, countBuffer, kMaxDrawCount, sizeof(DrawRecord), 0, 0);
    cl->EndRenderPass();
    cl->Barrier(ResourceBarrier::CreateTextureBarrier(target, ResourceState::RenderTarget, ResourceState::CopySource));
    cl->CopyTextureToBuffer(target, readback, kCellTargetDim, kCellTargetDim);
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->WaitForIdle();

    EXPECT_EQ(ReadLitCells(*device, readback), CellRange(0u, kCount));

    device->DestroyBuffer(readback);
    device->DestroyTexture(target);
    device->DestroyBuffer(countBuffer);
    device->DestroyBuffer(indexBuffer);
    device->DestroyBuffer(recordBuffer);
    device->Shutdown();
}

// A count that a blit rewrites between render passes is the count the next
// draw uses. Each blit follows a pass without an indirect-count draw, which
// leaves the translation encoded before that pass open: a draw served by it
// would read the count from before the blit.
TEST(MetalCommandList, DrawIndexedIndirectCountReadsACountABlitRewroteBetweenPasses)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    constexpr uint32_t kMaxDrawCount = 8;
    constexpr uint32_t kInitialCount = 2;
    constexpr uint32_t kCopiedCount = 6;
    constexpr uint32_t kFilledCount = 0;
    constexpr uint32_t kTexelCount = 3;
    constexpr uint32_t kBlitCount = 3;

    std::vector<DrawRecord> records(kMaxDrawCount);
    for (uint32_t i = 0; i < kMaxDrawCount; ++i)
    {
        records[i] = DrawRecord{kQuadIndexCount, 1u, 0u, static_cast<int32_t>(kQuadVertexCount * i), 0u};
    }
    const uint16_t quadIndices[kQuadIndexCount] = {0, 1, 2, 1, 3, 2};
    const BufferHandle recordBuffer = CreateBufferWithData(
        *device, static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::Indirect), records.data(),
        records.size() * sizeof(DrawRecord));
    const BufferHandle indexBuffer = CreateBufferWithData(
        *device, static_cast<uint32_t>(BufferUsage::Index), quadIndices, sizeof(quadIndices));
    const BufferHandle countBuffer = CreateBufferWithData(
        *device, static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::Indirect | BufferUsage::TransferDst),
        &kInitialCount, sizeof(kInitialCount));
    const BufferHandle copySource = CreateBufferWithData(
        *device, static_cast<uint32_t>(BufferUsage::TransferSrc), &kCopiedCount, sizeof(kCopiedCount));
    ASSERT_TRUE(recordBuffer.IsValid());
    ASSERT_TRUE(indexBuffer.IsValid());
    ASSERT_TRUE(countBuffer.IsValid());
    ASSERT_TRUE(copySource.IsValid());

    // One RGBA8 texel whose bytes read back as the 32-bit count kTexelCount.
    TextureDesc texelDesc{};
    texelDesc.width = 1;
    texelDesc.height = 1;
    texelDesc.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    texelDesc.usage = static_cast<uint32_t>(TextureUsage::TransferSrc | TextureUsage::TransferDst);
    const TextureHandle texel = device->CreateTexture(texelDesc);
    ASSERT_TRUE(texel.IsValid());
    const uint8_t texelBytes[4] = {static_cast<uint8_t>(kTexelCount), 0u, 0u, 0u};
    IDevice::TextureUploadRequest upload{};
    upload.Texture = texel;
    upload.Pixels = texelBytes;
    upload.Width = 1;
    upload.Height = 1;
    upload.RowPitchBytes = sizeof(texelBytes);
    const IDevice::GpuSyncToken uploaded = device->SubmitTextureUploads(&upload, 1);
    ASSERT_TRUE(uploaded.IsValid());
    ASSERT_TRUE(device->WaitGpuSyncToken(uploaded, 5'000'000'000ull));

    const PipelineHandle pipeline = CreateCellQuadPipeline(*device, TextureFormat::BGRA8_UNORM, /*additive=*/false);
    ASSERT_TRUE(pipeline.IsValid());
    const TextureHandle idleTarget = CreateCellTarget(*device, TextureFormat::BGRA8_UNORM);
    ASSERT_TRUE(idleTarget.IsValid());
    std::vector<TextureHandle> targets;
    std::vector<BufferHandle> readbacks;
    for (uint32_t blit = 0; blit < kBlitCount; ++blit)
    {
        targets.push_back(CreateCellTarget(*device, TextureFormat::BGRA8_UNORM));
        readbacks.push_back(CreateCellReadback(*device, 4));
        ASSERT_TRUE(targets.back().IsValid());
        ASSERT_TRUE(readbacks.back().IsValid());
    }

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    for (uint32_t blit = 0; blit < kBlitCount; ++blit)
    {
        BeginCellPass(*cl, idleTarget, pipeline, indexBuffer, IndexType::Uint16);
        cl->EndRenderPass();
        // The copy waits for the previous pass's counted draw to read the count.
        cl->Barrier(ResourceBarrier::CreateBufferBarrier(countBuffer, ResourceState::IndirectArgs,
                                                         ResourceState::CopyDest));
        switch (blit)
        {
        case 0:
            cl->CopyBuffer(copySource, countBuffer, sizeof(kCopiedCount));
            break;
        case 1:
            cl->FillBuffer(countBuffer, 0, sizeof(kFilledCount), kFilledCount);
            break;
        default:
            cl->CopyTextureToBuffer(texel, countBuffer, 1, 1);
            break;
        }
        cl->Barrier(ResourceBarrier::CreateBufferBarrier(countBuffer, ResourceState::CopyDest,
                                                         ResourceState::IndirectArgs));
        BeginCellPass(*cl, targets[blit], pipeline, indexBuffer, IndexType::Uint16);
        cl->DrawIndexedIndirectCount(recordBuffer, countBuffer, kMaxDrawCount, sizeof(DrawRecord), 0, 0);
        cl->EndRenderPass();
    }
    for (uint32_t blit = 0; blit < kBlitCount; ++blit)
    {
        cl->Barrier(
            ResourceBarrier::CreateTextureBarrier(targets[blit], ResourceState::RenderTarget, ResourceState::CopySource));
        cl->CopyTextureToBuffer(targets[blit], readbacks[blit], kCellTargetDim, kCellTargetDim);
    }
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->WaitForIdle();

    EXPECT_EQ(ReadLitCells(*device, readbacks[0]), CellRange(0u, kCopiedCount)) << "after CopyBuffer";
    EXPECT_EQ(ReadLitCells(*device, readbacks[1]), CellRange(0u, kFilledCount)) << "after FillBuffer";
    EXPECT_EQ(ReadLitCells(*device, readbacks[2]), CellRange(0u, kTexelCount)) << "after CopyTextureToBuffer";

    for (uint32_t blit = 0; blit < kBlitCount; ++blit)
    {
        device->DestroyBuffer(readbacks[blit]);
        device->DestroyTexture(targets[blit]);
    }
    device->DestroyTexture(idleTarget);
    device->DestroyTexture(texel);
    device->DestroyBuffer(copySource);
    device->DestroyBuffer(countBuffer);
    device->DestroyBuffer(indexBuffer);
    device->DestroyBuffer(recordBuffer);
    device->Shutdown();
}

// A count that a compute dispatch rewrites between two passes is the count the
// later pass draws with. The pass before the dispatch has no indirect-count
// draw, so the translation encoded before it is still open; compute recorded
// after it must seal it, or the later pass would draw from a translation that
// ran before the dispatch.
TEST(MetalCommandList, DrawIndexedIndirectCountReadsACountAComputePassRewroteBetweenPasses)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    constexpr uint32_t kMaxDrawCount = 8;
    constexpr uint32_t kInitialCount = 2;
    std::vector<DrawRecord> records(kMaxDrawCount);
    for (uint32_t i = 0; i < kMaxDrawCount; ++i)
    {
        records[i] = DrawRecord{kQuadIndexCount, 1u, 0u, static_cast<int32_t>(kQuadVertexCount * i), 0u};
    }
    const uint16_t quadIndices[kQuadIndexCount] = {0, 1, 2, 1, 3, 2};
    const BufferHandle recordBuffer = CreateBufferWithData(
        *device, static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::Indirect), records.data(),
        records.size() * sizeof(DrawRecord));
    const BufferHandle indexBuffer = CreateBufferWithData(
        *device, static_cast<uint32_t>(BufferUsage::Index), quadIndices, sizeof(quadIndices));
    const BufferHandle countBuffer = CreateBufferWithData(
        *device, static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::Indirect), &kInitialCount,
        sizeof(kInitialCount));
    ASSERT_TRUE(recordBuffer.IsValid() && indexBuffer.IsValid() && countBuffer.IsValid());

    static const char* kWriteCount = R"(
#version 450
layout(local_size_x = 1) in;
layout(set = 0, binding = 0, std430) buffer Counts { uint values[]; } uCounts;
void main() { uCounts.values[0] = 7u; }
)";
    const std::vector<uint8_t> compSpv = CompileGlsl(kWriteCount, shaderc_compute_shader, "write-count.comp");
    ASSERT_FALSE(compSpv.empty());
    DescriptorSetLayoutDesc layout{};
    DescriptorBinding storage{};
    storage.binding = 0;
    storage.type = DescriptorType::StorageBuffer;
    storage.shaderStages = kShaderStageCompute;
    layout.bindings.push_back(storage);
    PipelineDesc computeDesc{};
    computeDesc.type = PipelineType::Compute;
    computeDesc.computeShader = compSpv;
    computeDesc.descriptorSetLayouts = {layout};
    const PipelineHandle computePipeline = device->CreatePipeline(computeDesc);
    ASSERT_TRUE(computePipeline.IsValid());
    DescriptorSetDesc setDesc{};
    setDesc.layout = layout;
    const DescriptorSetHandle set = device->CreateDescriptorSet(setDesc);
    device->UpdateStorageBufferBinding(set, 0, countBuffer, 0, sizeof(uint32_t));

    const PipelineHandle pipeline = CreateCellQuadPipeline(*device, TextureFormat::BGRA8_UNORM, false);
    const TextureHandle idleTarget = CreateCellTarget(*device, TextureFormat::BGRA8_UNORM);
    const TextureHandle target = CreateCellTarget(*device, TextureFormat::BGRA8_UNORM);
    const BufferHandle readback = CreateCellReadback(*device, 4);
    ASSERT_TRUE(pipeline.IsValid() && idleTarget.IsValid() && target.IsValid() && readback.IsValid());

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    BeginCellPass(*cl, idleTarget, pipeline, indexBuffer, IndexType::Uint16);
    cl->EndRenderPass();
    cl->SetPipeline(computePipeline);
    cl->BindDescriptorSet(0, set, computePipeline);
    cl->Dispatch(1, 1, 1);
    // Order the write without sealing the previous translation through a resource barrier.
    if (MetalDeviceTestAccess::UsesMetal4(*device))
        static_cast<Metal4CommandList&>(*cl).StageBarrier(MTL::StageDispatch, MTL::StageDispatch);
    BeginCellPass(*cl, target, pipeline, indexBuffer, IndexType::Uint16);
    cl->DrawIndexedIndirectCount(recordBuffer, countBuffer, kMaxDrawCount, sizeof(DrawRecord), 0, 0);
    cl->EndRenderPass();
    cl->Barrier(ResourceBarrier::CreateTextureBarrier(target, ResourceState::RenderTarget, ResourceState::CopySource));
    cl->CopyTextureToBuffer(target, readback, kCellTargetDim, kCellTargetDim);
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->WaitForIdle();

    EXPECT_EQ(ReadLitCells(*device, readback), CellRange(0u, 7u)) << "after a compute rewrite";

    device->DestroyBuffer(readback);
    device->DestroyTexture(target);
    device->DestroyTexture(idleTarget);
    device->DestroyDescriptorSet(set);
    device->DestroyBuffer(countBuffer);
    device->DestroyBuffer(indexBuffer);
    device->DestroyBuffer(recordBuffer);
    device->Shutdown();
}

// A count that a render pass writes through a writable binding is the count a
// later pass draws with. The writing pass has no indirect-count draw of its
// own, so the translation encoded before it is still open: a draw served by
// it would read the count from before the write.
TEST(MetalCommandList, DrawIndexedIndirectCountReadsACountAnEarlierRenderPassWrote)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    constexpr uint32_t kMaxDrawCount = 8;
    constexpr uint32_t kInitialCount = 1;
    constexpr uint32_t kWrittenCount = 5;

    std::vector<DrawRecord> records(kMaxDrawCount);
    for (uint32_t i = 0; i < kMaxDrawCount; ++i)
    {
        records[i] = DrawRecord{kQuadIndexCount, 1u, 0u, static_cast<int32_t>(kQuadVertexCount * i), 0u};
    }
    const uint16_t quadIndices[kQuadIndexCount] = {0, 1, 2, 1, 3, 2};
    const BufferHandle recordBuffer = CreateBufferWithData(
        *device, static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::Indirect), records.data(),
        records.size() * sizeof(DrawRecord));
    const BufferHandle indexBuffer = CreateBufferWithData(
        *device, static_cast<uint32_t>(BufferUsage::Index), quadIndices, sizeof(quadIndices));
    const BufferHandle countBuffer = CreateBufferWithData(
        *device, static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::Indirect), &kInitialCount,
        sizeof(kInitialCount));
    ASSERT_TRUE(recordBuffer.IsValid());
    ASSERT_TRUE(indexBuffer.IsValid());
    ASSERT_TRUE(countBuffer.IsValid());

    // A full-target triangle whose fragments store kWrittenCount into the
    // count through a storage-buffer binding.
    static const char* kTriangleVert = R"(
#version 450
void main()
{
    vec2 corner = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
    gl_Position = vec4(corner * 2.0 - 1.0, 0.5, 1.0);
}
)";
    static const char* kWriteCountFrag = R"(
#version 450
layout(set = 0, binding = 0, std430) buffer Counts { uint values[]; } uCounts;
layout(location = 0) out vec4 outColor;
void main()
{
    uCounts.values[0] = 5u;
    outColor = vec4(0.0);
}
)";
    const std::vector<uint8_t> vertSpv = CompileGlsl(kTriangleVert, shaderc_vertex_shader, "write-count.vert");
    const std::vector<uint8_t> fragSpv = CompileGlsl(kWriteCountFrag, shaderc_fragment_shader, "write-count.frag");
    ASSERT_FALSE(vertSpv.empty());
    ASSERT_FALSE(fragSpv.empty());
    DescriptorSetLayoutDesc layout{};
    DescriptorBinding storage{};
    storage.binding = 0;
    storage.type = DescriptorType::StorageBuffer;
    storage.shaderStages = kShaderStageFragment;
    layout.bindings.push_back(storage);
    PipelineDesc writeDesc{};
    writeDesc.type = PipelineType::Graphics;
    writeDesc.vertexShader = vertSpv;
    writeDesc.pixelShader = fragSpv;
    writeDesc.descriptorSetLayouts = {layout};
    writeDesc.colorAttachmentFormats = {static_cast<uint32_t>(TextureFormat::BGRA8_UNORM)};
    writeDesc.rasterizationState.cullMode = CullModeFlagBits::None;
    writeDesc.depthStencilState.depthTestEnable = false;
    writeDesc.depthStencilState.depthWriteEnable = false;
    writeDesc.debugName = "WriteIndirectCountFromFragments";
    const PipelineHandle writePipeline = device->CreatePipeline(writeDesc);
    ASSERT_TRUE(writePipeline.IsValid());
    DescriptorSetDesc setDesc{};
    setDesc.layout = layout;
    const DescriptorSetHandle set = device->CreateDescriptorSet(setDesc);
    ASSERT_TRUE(set.IsValid());
    device->UpdateStorageBufferBinding(set, 0, countBuffer, 0, sizeof(kInitialCount));

    const PipelineHandle pipeline = CreateCellQuadPipeline(*device, TextureFormat::BGRA8_UNORM, /*additive=*/false);
    ASSERT_TRUE(pipeline.IsValid());
    const TextureHandle writeTarget = CreateCellTarget(*device, TextureFormat::BGRA8_UNORM);
    const TextureHandle target = CreateCellTarget(*device, TextureFormat::BGRA8_UNORM);
    const BufferHandle readback = CreateCellReadback(*device, 4);
    ASSERT_TRUE(writeTarget.IsValid());
    ASSERT_TRUE(target.IsValid());
    ASSERT_TRUE(readback.IsValid());

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    BeginCellPass(*cl, writeTarget, writePipeline, indexBuffer, IndexType::Uint16);
    cl->BindDescriptorSet(0, set, writePipeline);
    cl->Draw(3, 1);
    cl->EndRenderPass();
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(countBuffer, ResourceState::UnorderedAccess, ResourceState::IndirectArgs));
    BeginCellPass(*cl, target, pipeline, indexBuffer, IndexType::Uint16);
    cl->DrawIndexedIndirectCount(recordBuffer, countBuffer, kMaxDrawCount, sizeof(DrawRecord), 0, 0);
    cl->EndRenderPass();
    cl->Barrier(ResourceBarrier::CreateTextureBarrier(target, ResourceState::RenderTarget, ResourceState::CopySource));
    cl->CopyTextureToBuffer(target, readback, kCellTargetDim, kCellTargetDim);
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->WaitForIdle();

    EXPECT_EQ(ReadLitCells(*device, readback), CellRange(0u, kWrittenCount));

    device->DestroyBuffer(readback);
    device->DestroyTexture(target);
    device->DestroyTexture(writeTarget);
    device->DestroyDescriptorSet(set);
    device->DestroyBuffer(countBuffer);
    device->DestroyBuffer(indexBuffer);
    device->DestroyBuffer(recordBuffer);
    device->Shutdown();
}

static void ExpectComputeWritesStorageBuffer()
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    static const char* kComp = R"(
#version 450
layout(local_size_x = 16) in;
layout(set = 0, binding = 0, std430) buffer Out { uint values[]; } uOut;
layout(push_constant) uniform Push { uint base; } uPush;
void main()
{
    if (gl_GlobalInvocationID.x < uOut.values.length())
        uOut.values[gl_GlobalInvocationID.x] = uPush.base + gl_GlobalInvocationID.x;
}
)";
    std::vector<uint8_t> compSpv = CompileGlsl(kComp, shaderc_compute_shader, "fill.comp");
    ASSERT_FALSE(compSpv.empty());

    constexpr uint32_t kCount = 64;
    BufferDesc bufDesc{};
    bufDesc.size = kCount * 4;
    bufDesc.usage = static_cast<uint32_t>(BufferUsage::Storage);
    BufferHandle buffer = device->CreateBuffer(bufDesc);
    ASSERT_TRUE(buffer.IsValid());

    DescriptorSetLayoutDesc layout{};
    {
        DescriptorBinding storage{};
        storage.binding = 0;
        storage.type = DescriptorType::StorageBuffer;
        storage.shaderStages = kShaderStageCompute;
        layout.bindings.push_back(storage);
    }

    PipelineDesc pipelineDesc{};
    pipelineDesc.type = PipelineType::Compute;
    pipelineDesc.computeShader = compSpv;
    pipelineDesc.descriptorSetLayouts = {layout};
    pipelineDesc.pushConstantSize = 4;
    pipelineDesc.pushConstantStagesMask = kShaderStageCompute;
    pipelineDesc.debugName = "MetalSpirvComputeFill";
    PipelineHandle pipeline = device->CreatePipeline(pipelineDesc);
    ASSERT_TRUE(pipeline.IsValid());

    DescriptorSetDesc setDesc{};
    setDesc.layout = layout;
    DescriptorSetHandle set = device->CreateDescriptorSet(setDesc);
    ASSERT_TRUE(set.IsValid());
    device->UpdateStorageBufferBinding(set, 0, buffer, 0, bufDesc.size);

    const uint32_t base = 1000;
    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    cl->SetPipeline(pipeline);
    cl->BindDescriptorSet(0, set, pipeline);
    cl->SetConstants(0, sizeof(base), &base);
    cl->Dispatch(kCount / 16, 1, 1);
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->WaitForIdle();

    const uint32_t* mapped = static_cast<const uint32_t*>(device->MapBuffer(buffer));
    ASSERT_NE(mapped, nullptr);
    for (uint32_t i = 0; i < kCount; ++i)
    {
        ASSERT_EQ(mapped[i], base + i) << "element " << i;
    }

    device->DestroyDescriptorSet(set);
    device->DestroyBuffer(buffer);
    device->Shutdown();
}

TEST(MetalSpirvPipeline, ComputeWritesStorageBuffer)
{
    ExpectComputeWritesStorageBuffer();
}

// A barrier orders all earlier work in its source stages, as a Vulkan pipeline barrier does, not
// only the resource it names: the second dispatch overwrites a buffer that the first dispatch reads
// late, and the only barrier between them names a buffer that only the second dispatch uses.
TEST(MetalSpirvPipeline, BarrierOrdersEarlierDispatchesOfUnnamedResources)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    static const char* kReadLate = R"(
#version 450
layout(local_size_x = 64) in;
layout(set = 0, binding = 0, std430) buffer Source { uint values[]; } uSource;
layout(set = 0, binding = 1, std430) buffer Out { uint values[]; } uOut;
void main()
{
    uint index = gl_GlobalInvocationID.x;
    if (index >= uOut.values.length())
        return;
    uint spin = index;
    for (uint step = 0u; step < 4096u; ++step)
        spin = spin * 1664525u + 1013904223u;
    uOut.values[index] = uSource.values[index] + (spin == 0xFFFFFFFFu ? 1u : 0u);
}
)";
    static const char* kOverwrite = R"(
#version 450
layout(local_size_x = 64) in;
layout(set = 0, binding = 0, std430) buffer Source { uint values[]; } uSource;
layout(set = 0, binding = 1, std430) buffer Marker { uint values[]; } uMarker;
void main()
{
    if (gl_GlobalInvocationID.x < uSource.values.length())
    {
        uSource.values[gl_GlobalInvocationID.x] = 999u;
        uMarker.values[gl_GlobalInvocationID.x] = 1u;
    }
}
)";
    const std::vector<uint8_t> readLateSpv = CompileGlsl(kReadLate, shaderc_compute_shader, "read_late.comp");
    const std::vector<uint8_t> overwriteSpv = CompileGlsl(kOverwrite, shaderc_compute_shader, "overwrite.comp");
    ASSERT_FALSE(readLateSpv.empty());
    ASSERT_FALSE(overwriteSpv.empty());

    constexpr uint32_t kCount = 1u << 16;
    constexpr uint32_t kGroupSize = 64;
    constexpr uint32_t kSourceValue = 7;
    BufferDesc bufferDesc{};
    bufferDesc.size = kCount * sizeof(uint32_t);
    bufferDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
    const BufferHandle source = device->CreateBuffer(bufferDesc);
    const BufferHandle out = device->CreateBuffer(bufferDesc);
    const BufferHandle marker = device->CreateBuffer(bufferDesc);
    ASSERT_TRUE(source.IsValid() && out.IsValid() && marker.IsValid());

    DescriptorSetLayoutDesc readLayout{};
    DescriptorSetLayoutDesc overwriteLayout{};
    for (uint32_t binding = 0; binding < 2; ++binding)
    {
        DescriptorBinding storage{};
        storage.binding = binding;
        storage.type = DescriptorType::StorageBuffer;
        storage.shaderStages = kShaderStageCompute;
        readLayout.bindings.push_back(storage);
        overwriteLayout.bindings.push_back(storage);
    }
    PipelineDesc readDesc{};
    readDesc.type = PipelineType::Compute;
    readDesc.computeShader = readLateSpv;
    readDesc.descriptorSetLayouts = {readLayout};
    readDesc.debugName = "MetalBarrierReadLate";
    PipelineDesc overwriteDesc{};
    overwriteDesc.type = PipelineType::Compute;
    overwriteDesc.computeShader = overwriteSpv;
    overwriteDesc.descriptorSetLayouts = {overwriteLayout};
    overwriteDesc.debugName = "MetalBarrierOverwrite";
    const PipelineHandle readPipeline = device->CreatePipeline(readDesc);
    const PipelineHandle overwritePipeline = device->CreatePipeline(overwriteDesc);
    ASSERT_TRUE(readPipeline.IsValid() && overwritePipeline.IsValid());

    DescriptorSetDesc readSetDesc{};
    readSetDesc.layout = readLayout;
    const DescriptorSetHandle readSet = device->CreateDescriptorSet(readSetDesc);
    DescriptorSetDesc overwriteSetDesc{};
    overwriteSetDesc.layout = overwriteLayout;
    const DescriptorSetHandle overwriteSet = device->CreateDescriptorSet(overwriteSetDesc);
    ASSERT_TRUE(readSet.IsValid() && overwriteSet.IsValid());
    device->UpdateStorageBufferBinding(readSet, 0, source, 0, bufferDesc.size);
    device->UpdateStorageBufferBinding(readSet, 1, out, 0, bufferDesc.size);
    device->UpdateStorageBufferBinding(overwriteSet, 0, source, 0, bufferDesc.size);
    device->UpdateStorageBufferBinding(overwriteSet, 1, marker, 0, bufferDesc.size);

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    cl->FillBuffer(source, 0, bufferDesc.size, kSourceValue);
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(source, ResourceState::CopyDest, ResourceState::UnorderedAccess));
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(out, ResourceState::Undefined, ResourceState::UnorderedAccess));
    cl->SetPipeline(readPipeline);
    cl->BindDescriptorSet(0, readSet, readPipeline);
    cl->Dispatch(kCount / kGroupSize, 1, 1);
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(marker, ResourceState::ShaderResource, ResourceState::UnorderedAccess));
    cl->SetPipeline(overwritePipeline);
    cl->BindDescriptorSet(0, overwriteSet, overwritePipeline);
    cl->Dispatch(kCount / kGroupSize, 1, 1);
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->WaitForIdle();

    const uint32_t* mapped = static_cast<const uint32_t*>(device->MapBuffer(out));
    ASSERT_NE(mapped, nullptr);
    uint32_t overwrittenFirst = 0;
    for (uint32_t i = 0; i < kCount; ++i)
    {
        if (mapped[i] != kSourceValue)
            ++overwrittenFirst;
    }
    EXPECT_EQ(overwrittenFirst, 0u) << "the overwrite ran before the earlier dispatch read the buffer";

    device->DestroyDescriptorSet(readSet);
    device->DestroyDescriptorSet(overwriteSet);
    device->DestroyBuffer(source);
    device->DestroyBuffer(out);
    device->DestroyBuffer(marker);
    device->Shutdown();
}

// Compute writes into per-mip storage image views across RenderGraph-style BeginEvent/EndEvent
// pass boundaries must be visible to a subsequent fragment pass sampling through a per-layer view.
TEST(MetalSpirvPipeline, ComputeMipViewWriteSampledByFragmentLayerViewAcrossPassEvents)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    static const char* kWriteMip0Comp = R"(
#version 450
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;
layout(set = 0, binding = 0, rg16f) uniform writeonly image2DArray uDst;
layout(push_constant) uniform Push { vec4 value; } uPush;
void main()
{
    ivec3 dstSize = imageSize(uDst);
    if (gl_GlobalInvocationID.x >= uint(dstSize.x) || gl_GlobalInvocationID.y >= uint(dstSize.y) ||
        gl_GlobalInvocationID.z >= uint(dstSize.z))
        return;
    imageStore(uDst, ivec3(gl_GlobalInvocationID), vec4(uPush.value.xy, 0.0, 1.0));
}
)";
    static const char* kReduceMip1Comp = R"(
#version 450
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;
layout(set = 0, binding = 0) uniform sampler2DArray uSrc;
layout(set = 0, binding = 1, rg16f) uniform writeonly image2DArray uDst;
void main()
{
    ivec3 dstSize = imageSize(uDst);
    if (gl_GlobalInvocationID.x >= uint(dstSize.x) || gl_GlobalInvocationID.y >= uint(dstSize.y) ||
        gl_GlobalInvocationID.z >= uint(dstSize.z))
        return;
    vec4 v = texelFetch(uSrc, ivec3(gl_GlobalInvocationID.xy * 2u, gl_GlobalInvocationID.z), 0);
    imageStore(uDst, ivec3(gl_GlobalInvocationID), v);
}
)";
    static const char* kVert = R"(
#version 450
void main()
{
    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";
    static const char* kFrag = R"(
#version 450
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D uLayerTex;
void main()
{
    vec2 v = texelFetch(uLayerTex, ivec2(0, 0), 1).rg;
    outColor = vec4(v.x, v.y, 0.0, 1.0);
}
)";
    const std::vector<uint8_t> writeSpv = CompileGlsl(kWriteMip0Comp, shaderc_compute_shader, "write_mip0.comp");
    const std::vector<uint8_t> reduceSpv = CompileGlsl(kReduceMip1Comp, shaderc_compute_shader, "reduce_mip1.comp");
    const std::vector<uint8_t> vertSpv = CompileGlsl(kVert, shaderc_vertex_shader, "layer_read.vert");
    const std::vector<uint8_t> fragSpv = CompileGlsl(kFrag, shaderc_fragment_shader, "layer_read.frag");
    ASSERT_FALSE(writeSpv.empty());
    ASSERT_FALSE(reduceSpv.empty());
    ASSERT_FALSE(vertSpv.empty());
    ASSERT_FALSE(fragSpv.empty());

    constexpr uint32_t kDim = 32;
    TextureDesc pyramidDesc{};
    pyramidDesc.width = kDim;
    pyramidDesc.height = kDim;
    pyramidDesc.mipLevels = 2;
    pyramidDesc.arrayLayers = 2;
    pyramidDesc.format = static_cast<uint32_t>(TextureFormat::R16G16_FLOAT);
    pyramidDesc.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource);
    pyramidDesc.flags = TextureCreateFlags::ForceArrayView;
    const TextureHandle pyramid = device->CreateTexture(pyramidDesc);
    ASSERT_TRUE(pyramid.IsValid());

    TextureViewDesc mip0Desc{};
    mip0Desc.viewType = TextureViewType::View2DArray;
    mip0Desc.baseMip = 0;
    mip0Desc.levelCount = 1;
    mip0Desc.baseLayer = 0;
    mip0Desc.layerCount = 2;
    const TextureViewHandle mip0View = device->CreateTextureView(pyramid, mip0Desc);

    TextureViewDesc mip1Desc = mip0Desc;
    mip1Desc.baseMip = 1;
    const TextureViewHandle mip1View = device->CreateTextureView(pyramid, mip1Desc);

    TextureViewDesc layer0Desc{};
    layer0Desc.viewType = TextureViewType::View2D;
    layer0Desc.baseMip = 0;
    layer0Desc.levelCount = 2;
    layer0Desc.baseLayer = 0;
    layer0Desc.layerCount = 1;
    const TextureViewHandle layer0View = device->CreateTextureView(pyramid, layer0Desc);
    ASSERT_TRUE(mip0View.IsValid() && mip1View.IsValid() && layer0View.IsValid());

    TextureDesc rtDesc{};
    rtDesc.width = 4;
    rtDesc.height = 4;
    rtDesc.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    rtDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::TransferSrc);
    const TextureHandle rt = device->CreateTexture(rtDesc);
    ASSERT_TRUE(rt.IsValid());

    BufferDesc readbackDesc{};
    readbackDesc.size = 4u * 4u * 4u;
    readbackDesc.usage = static_cast<uint32_t>(BufferUsage::TransferDst);
    readbackDesc.memoryUsage = BufferMemoryUsage::Readback;
    readbackDesc.flags = BufferCreateFlags::PersistentlyMapped;
    const BufferHandle readback = device->CreateBuffer(readbackDesc);
    ASSERT_TRUE(readback.IsValid());

    const SamplerHandle sampler = device->CreateSampler(SamplerDesc::PointClamp());
    ASSERT_TRUE(sampler.IsValid());

    DescriptorSetLayoutDesc writeLayout{};
    writeLayout.bindings = {{0, DescriptorType::StorageImage, 1, kShaderStageCompute}};
    DescriptorSetLayoutDesc reduceLayout{};
    reduceLayout.bindings = {
        {0, DescriptorType::CombinedImageSampler, 1, kShaderStageCompute},
        {1, DescriptorType::StorageImage, 1, kShaderStageCompute},
    };
    DescriptorSetLayoutDesc drawLayout{};
    drawLayout.bindings = {{0, DescriptorType::CombinedImageSampler, 1, kShaderStageFragment}};

    PipelineDesc writePipeDesc{};
    writePipeDesc.type = PipelineType::Compute;
    writePipeDesc.computeShader = writeSpv;
    writePipeDesc.descriptorSetLayouts = {writeLayout};
    writePipeDesc.pushConstantSize = sizeof(float) * 4;
    writePipeDesc.pushConstantStagesMask = kShaderStageCompute;
    const PipelineHandle writePipe = device->CreatePipeline(writePipeDesc);

    PipelineDesc reducePipeDesc{};
    reducePipeDesc.type = PipelineType::Compute;
    reducePipeDesc.computeShader = reduceSpv;
    reducePipeDesc.descriptorSetLayouts = {reduceLayout};
    const PipelineHandle reducePipe = device->CreatePipeline(reducePipeDesc);

    PipelineDesc drawPipeDesc{};
    drawPipeDesc.type = PipelineType::Graphics;
    drawPipeDesc.vertexShader = vertSpv;
    drawPipeDesc.pixelShader = fragSpv;
    drawPipeDesc.descriptorSetLayouts = {drawLayout};
    drawPipeDesc.colorAttachmentFormats = {static_cast<uint32_t>(TextureFormat::RGBA8_UNORM)};
    drawPipeDesc.rasterizationState.cullMode = CullModeFlagBits::None;
    drawPipeDesc.depthStencilState.depthTestEnable = false;
    drawPipeDesc.depthStencilState.depthWriteEnable = false;
    const PipelineHandle drawPipe = device->CreatePipeline(drawPipeDesc);
    ASSERT_TRUE(writePipe.IsValid() && reducePipe.IsValid() && drawPipe.IsValid());

    DescriptorSetDesc writeSetDesc{};
    writeSetDesc.layout = writeLayout;
    const DescriptorSetHandle writeSet = device->CreateDescriptorSet(writeSetDesc);
    DescriptorSetDesc reduceSetDesc{};
    reduceSetDesc.layout = reduceLayout;
    const DescriptorSetHandle reduceSet = device->CreateDescriptorSet(reduceSetDesc);
    DescriptorSetDesc drawSetDesc{};
    drawSetDesc.layout = drawLayout;
    const DescriptorSetHandle drawSet = device->CreateDescriptorSet(drawSetDesc);
    ASSERT_TRUE(writeSet.IsValid() && reduceSet.IsValid() && drawSet.IsValid());

    device->UpdateStorageImageBinding(writeSet, 0, mip0View);
    device->UpdateCombinedImageSamplerBinding(reduceSet, 0, pyramid, sampler);
    device->UpdateStorageImageBinding(reduceSet, 1, mip1View);
    device->UpdateCombinedImageSamplerBinding(drawSet, 0, layer0View, sampler);

    const std::array<std::pair<float, float>, 6> kValues{{
        {0.20f, 0.80f},
        {0.85f, 0.15f},
        {0.40f, 0.60f},
        {0.90f, 0.10f},
        {0.15f, 0.85f},
        {0.65f, 0.35f},
    }};
    for (size_t iter = 0; iter < kValues.size(); ++iter)
    {
        const float push[4] = {kValues[iter].first, kValues[iter].second, 0.0f, 1.0f};
        auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
        cl->Begin();

        cl->BeginEvent("WriteMip0");
        ResourceBarrier initBarrier = ResourceBarrier::CreateTextureBarrier(
            pyramid, ResourceState::Undefined, ResourceState::UnorderedAccess, 0u, 2u, 0u, 2u);
        initBarrier.dstStageMask = static_cast<uint64_t>(PipelineStageMask::ComputeShader);
        initBarrier.dstAccessMask = static_cast<uint64_t>(ResourceAccessMask::ShaderWrite);
        cl->Barrier(initBarrier);
        cl->SetPipeline(writePipe);
        cl->BindDescriptorSet(0, writeSet, writePipe);
        cl->SetConstants(0, sizeof(push), push);
        cl->Dispatch(kDim / 8, kDim / 8, 2);
        cl->EndEvent();

        cl->BeginEvent("ReduceMip1");
        ResourceBarrier mipBarrier = ResourceBarrier::CreateTextureBarrier(
            pyramid, ResourceState::UnorderedAccess, ResourceState::ShaderResource, 0u, 1u, 0u, 2u);
        mipBarrier.srcStageMask = static_cast<uint64_t>(PipelineStageMask::ComputeShader);
        mipBarrier.dstStageMask = static_cast<uint64_t>(PipelineStageMask::ComputeShader);
        mipBarrier.srcAccessMask = static_cast<uint64_t>(ResourceAccessMask::ShaderWrite);
        mipBarrier.dstAccessMask = static_cast<uint64_t>(ResourceAccessMask::ShaderRead);
        cl->Barrier(mipBarrier);
        cl->SetPipeline(reducePipe);
        cl->BindDescriptorSet(0, reduceSet, reducePipe);
        cl->Dispatch((kDim / 2) / 8, (kDim / 2) / 8, 2);
        cl->EndEvent();

        cl->BeginEvent("SampleLayer");
        ResourceBarrier fragBarrier = ResourceBarrier::CreateTextureBarrier(
            pyramid, ResourceState::UnorderedAccess, ResourceState::ShaderResource, 0u, 2u, 0u, 2u);
        fragBarrier.srcStageMask = static_cast<uint64_t>(PipelineStageMask::ComputeShader);
        fragBarrier.dstStageMask = static_cast<uint64_t>(PipelineStageMask::GraphicsFragment);
        fragBarrier.srcAccessMask = static_cast<uint64_t>(ResourceAccessMask::ShaderWrite);
        fragBarrier.dstAccessMask = static_cast<uint64_t>(ResourceAccessMask::ShaderRead);
        cl->Barrier(fragBarrier);
        RenderPassDesc rp{};
        rp.colorTargets[0] = rt;
        rp.colorTargetCount = 1;
        rp.clearColor[0] = true;
        rp.clearColorValue[0] = GameEngine::ColorLinear(0.0f, 0.0f, 0.0f, 1.0f);
        cl->BeginRenderPass(rp);
        cl->SetViewport(0.0f, 0.0f, 4.0f, 4.0f);
        cl->SetScissor(0u, 0u, 4u, 4u);
        cl->SetPipeline(drawPipe);
        cl->BindDescriptorSet(0, drawSet, drawPipe);
        cl->Draw(3, 1);
        cl->EndRenderPass();
        cl->EndEvent();

        cl->Barrier(ResourceBarrier::CreateTextureBarrier(rt, ResourceState::RenderTarget, ResourceState::CopySource));
        cl->CopyTextureToBuffer(rt, readback, 4u, 4u);
        cl->End();
        device->ExecuteCommandLists({cl.get()});
        device->WaitForIdle();

        const uint8_t* pixels = static_cast<const uint8_t*>(device->MapBuffer(readback));
        ASSERT_NE(pixels, nullptr);
        const int expectedR = static_cast<int>(std::lround(kValues[iter].first * 255.0f));
        const int expectedG = static_cast<int>(std::lround(kValues[iter].second * 255.0f));
        EXPECT_NEAR(pixels[0], expectedR, 4) << "iteration " << iter << " R mismatch";
        EXPECT_NEAR(pixels[1], expectedG, 4) << "iteration " << iter << " G mismatch";
        device->UnmapBuffer(readback);
    }

    device->DestroyDescriptorSet(drawSet);
    device->DestroyDescriptorSet(reduceSet);
    device->DestroyDescriptorSet(writeSet);
    device->DestroySampler(sampler);
    device->DestroyBuffer(readback);
    device->DestroyTexture(rt);
    device->DestroyTextureView(layer0View);
    device->DestroyTextureView(mip1View);
    device->DestroyTextureView(mip0View);
    device->DestroyTexture(pyramid);
    device->Shutdown();
}

TEST(MetalSpirvPipeline, CompatibilityDirectBindingsWriteStorageBufferAndReadItsLength)
{
    ScopedMetalCompatibility compatibility;
    ExpectComputeWritesStorageBuffer();
}

namespace
{
// Waits until `jobCount` jobs have started. Then asks `device` for the pipeline of each kernel in `ids`, in order
// from index `first`, and after the last kernel from index 0. Writes each pipeline to the same index of `handles`.
void CreateEveryKernel(IDevice& device, std::span<const ComputePipelineId> ids, std::span<PipelineHandle> handles,
                       std::atomic<uint32_t>& started, uint32_t jobCount, uint32_t first)
{
    started.fetch_add(1);
    while (started.load() < jobCount)
    {
    }
    for (size_t step = 0; step < ids.size(); ++step)
    {
        const size_t kernel = (first + step) % ids.size();
        handles[kernel] = device.GetOrCreateComputePipeline(ids[kernel]);
    }
}
} // namespace

// The CBT kernel set's shape on Metal: 23 compute pipelines specialised from one
// program, asked for from four threads at once (the device's build workers and a
// synchronous caller). Every thread gets the same pipeline for a kernel, so each
// was created once and none was displaced; MTLDevice creation and the translator
// are safe to run concurrently.
TEST(MetalSpirvPipeline, ConcurrentComputeBuildsCreateEachPipelineOnce)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    static const char* kComp = R"(
#version 450
layout(constant_id = 0) const uint KERNEL = 0;
layout(local_size_x = 16) in;
layout(set = 0, binding = 0, std430) buffer Out { uint values[]; } uOut;
void main()
{
    uOut.values[gl_GlobalInvocationID.x] = KERNEL;
}
)";
    std::vector<uint8_t> compSpv = CompileGlsl(kComp, shaderc_compute_shader, "kernels.comp");
    ASSERT_FALSE(compSpv.empty());
    const auto blob = std::make_shared<const std::vector<uint8_t>>(std::move(compSpv));

    DescriptorSetLayoutDesc layout{};
    DescriptorBinding storage{};
    storage.binding = 0;
    storage.type = DescriptorType::StorageBuffer;
    storage.shaderStages = kShaderStageCompute;
    layout.bindings.push_back(storage);
    const DescriptorSetLayoutId layoutId = device->InternDescriptorSetLayout(layout);

    constexpr uint32_t kKernels = 23;
    constexpr uint32_t kThreads = 4;
    constexpr uint32_t kStartStep = 6;
    std::array<ComputePipelineId, kKernels> ids{};
    for (uint32_t kernel = 0; kernel < kKernels; ++kernel)
    {
        ComputePipelineDesc desc{};
        desc.DebugName = "ConcurrentKernel" + std::to_string(kernel);
        desc.ComputeShader = blob;
        SpecializationConstants spec;
        spec.AddConstant(0u, kernel);
        desc.Specialization = std::move(spec);
        desc.DescriptorSetLayouts = {layoutId};
        ids[kernel] = device->InternComputePipeline(desc);
        ASSERT_TRUE(ids[kernel].IsValid());
    }

    std::array<std::array<PipelineHandle, kKernels>, kThreads> handles{};
    std::atomic<uint32_t> ready{0};
    // Each job spins until all kThreads jobs start, so the pool has one worker for each job.
    JobSystem::WorkStealingThreadPool pool(kThreads);
    JobSystem::JobCounter created;
    for (uint32_t job = 0; job < kThreads; ++job)
    {
        // Each job walks the kernels from a different start, so two jobs can ask for
        // the same kernel at the same time.
        const uint32_t first = job * kStartStep;
        std::span<PipelineHandle> jobHandles = handles[job];
        pool.Run([&device, &ids, &ready, jobHandles, first]
                 { CreateEveryKernel(*device, ids, jobHandles, ready, kThreads, first); },
                 created);
    }
    pool.Wait(created);

    for (uint32_t kernel = 0; kernel < kKernels; ++kernel)
    {
        ASSERT_TRUE(handles[0][kernel].IsValid()) << "kernel " << kernel;
        for (uint32_t job = 1; job < kThreads; ++job)
        {
            EXPECT_EQ(handles[job][kernel], handles[0][kernel]) << "kernel " << kernel << " was created twice";
        }
        EXPECT_EQ(device->TryGetWarmComputePipeline(ids[kernel]), handles[0][kernel]);
        for (uint32_t earlier = 0; earlier < kernel; ++earlier)
        {
            EXPECT_NE(handles[0][kernel], handles[0][earlier])
                << "kernels " << kernel << " and " << earlier << " share a pipeline";
        }
    }
    device->Shutdown();
}

namespace
{
// Set 0, binding 0: the one storage buffer the length pipeline writes to.
DescriptorSetLayoutDesc MakeLengthLayout()
{
    DescriptorSetLayoutDesc layout{};
    DescriptorBinding storage{};
    storage.binding = 0;
    storage.type = DescriptorType::StorageBuffer;
    storage.shaderStages = kShaderStageCompute;
    layout.bindings.push_back(storage);
    return layout;
}

// One invocation writes the element count of the runtime array at set 0,
// binding 0 into that array's element 0. The count comes from the buffer size
// the set's table carries, so element 0 names the table the dispatch read.
PipelineHandle CreateLengthPipeline(IDevice& device, const DescriptorSetLayoutDesc& layout)
{
    static const char* kComp = R"(
#version 450
layout(local_size_x = 1) in;
layout(set = 0, binding = 0, std430) buffer Out { uint values[]; } uOut;
void main()
{
    uOut.values[0] = uint(uOut.values.length());
}
)";
    std::vector<uint8_t> compSpv = CompileGlsl(kComp, shaderc_compute_shader, "length.comp");
    if (compSpv.empty())
    {
        return {};
    }
    PipelineDesc pipelineDesc{};
    pipelineDesc.type = PipelineType::Compute;
    pipelineDesc.computeShader = compSpv;
    pipelineDesc.descriptorSetLayouts = {layout};
    pipelineDesc.debugName = "MetalDescriptorSetLength";
    return device.CreatePipeline(pipelineDesc);
}

// A storage buffer of `length` uint32 elements, all zero.
BufferHandle CreateZeroedStorageBuffer(IDevice& device, uint32_t length)
{
    BufferDesc bufferDesc{};
    bufferDesc.size = length * sizeof(uint32_t);
    bufferDesc.usage = static_cast<uint32_t>(BufferUsage::Storage);
    BufferHandle buffer = device.CreateBuffer(bufferDesc);
    if (buffer.IsValid())
    {
        const std::vector<uint32_t> zeros(length, 0u);
        device.UpdateBuffer(buffer, 0, bufferDesc.size, zeros.data());
    }
    return buffer;
}

// Binds two sets of one lifetime one after another in one compute encoder and
// expects each dispatch to reach its own buffer and the size its own table
// carries. The later-created set is bound first: a transient set's table then
// starts the encoder's first bind at a non-zero offset in the arena's page, and
// the second bind only moves the offset.
void ExpectSetsInOneComputeEncoderReadTheirOwnTables(bool transient)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    const DescriptorSetLayoutDesc layout = MakeLengthLayout();
    PipelineHandle pipeline = CreateLengthPipeline(*device, layout);
    ASSERT_TRUE(pipeline.IsValid());

    constexpr uint32_t kLengths[] = {8, 16};
    std::vector<BufferHandle> buffers;
    std::vector<DescriptorSetHandle> sets;
    ASSERT_TRUE(device->BeginFrame());
    for (uint32_t length : kLengths)
    {
        buffers.push_back(CreateZeroedStorageBuffer(*device, length));
        ASSERT_TRUE(buffers.back().IsValid());
        DescriptorSetDesc setDesc{};
        setDesc.layout = layout;
        setDesc.transient = transient;
        sets.push_back(device->CreateDescriptorSet(setDesc));
        ASSERT_TRUE(sets.back().IsValid());
        device->UpdateStorageBufferBinding(sets.back(), 0, buffers.back(), 0, length * sizeof(uint32_t));
    }

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    cl->SetPipeline(pipeline);
    constexpr size_t kBindOrder[] = {1, 0};
    for (size_t i : kBindOrder)
    {
        cl->BindDescriptorSet(0, sets[i], pipeline);
        cl->Dispatch(1, 1, 1);
    }
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->FinalizeFrame();
    device->WaitForIdle();

    for (size_t i = 0; i < buffers.size(); ++i)
    {
        const uint32_t* mapped = static_cast<const uint32_t*>(device->MapBuffer(buffers[i]));
        ASSERT_NE(mapped, nullptr);
        EXPECT_EQ(mapped[0], kLengths[i]) << (transient ? "transient" : "persistent") << " set, dispatch " << i;
    }

    if (!transient)
    {
        for (DescriptorSetHandle set : sets)
        {
            device->DestroyDescriptorSet(set);
        }
    }
    for (BufferHandle buffer : buffers)
    {
        device->DestroyBuffer(buffer);
    }
    device->Shutdown();
}
} // namespace

// The transient sets of one frame share their arena's pages, so binding one
// after another in the same encoder must still hand each dispatch its own
// table, and the buffer sizes each table carries must reach the shader.
TEST(MetalDescriptorSets, TransientSetsInOneComputeEncoderReadTheirOwnTables)
{
    ExpectSetsInOneComputeEncoderReadTheirOwnTables(true);
}

// A persistent set owns its table, and its buffer sizes sit in that table after
// the entries; the size-constants entry must point at them.
TEST(MetalDescriptorSets, PersistentSetsInOneComputeEncoderReadTheirOwnTables)
{
    ExpectSetsInOneComputeEncoderReadTheirOwnTables(false);
}

namespace
{
constexpr size_t kBindingBufferSize = 256;

// Set 0: a uniform buffer at binding 0 and a storage buffer at binding 1.
DescriptorSetLayoutDesc MakeUniformStorageLayout()
{
    DescriptorSetLayoutDesc layout{};
    DescriptorBinding uniform{};
    uniform.binding = 0;
    uniform.type = DescriptorType::UniformBuffer;
    uniform.shaderStages = kShaderStageCompute;
    layout.bindings.push_back(uniform);
    DescriptorBinding storage{};
    storage.binding = 1;
    storage.type = DescriptorType::StorageBuffer;
    storage.shaderStages = kShaderStageCompute;
    layout.bindings.push_back(storage);
    return layout;
}

// A compute pipeline over MakeUniformStorageLayout. The residency tests only bind sets with it and never dispatch.
PipelineHandle CreateUniformStoragePipeline(IDevice& device, const DescriptorSetLayoutDesc& layout)
{
    static const char* kComp = R"(
#version 450
layout(local_size_x = 1) in;
layout(set = 0, binding = 0) uniform In { uint value; } uIn;
layout(set = 0, binding = 1, std430) buffer Out { uint values[]; } uOut;
void main()
{
    uOut.values[0] = uIn.value;
}
)";
    std::vector<uint8_t> compSpv = CompileGlsl(kComp, shaderc_compute_shader, "uniform-storage.comp");
    if (compSpv.empty())
    {
        return {};
    }
    PipelineDesc pipelineDesc{};
    pipelineDesc.type = PipelineType::Compute;
    pipelineDesc.computeShader = compSpv;
    pipelineDesc.descriptorSetLayouts = {layout};
    pipelineDesc.debugName = "MetalEncoderResidents";
    return device.CreatePipeline(pipelineDesc);
}

BufferHandle CreateBindingBuffer(IDevice& device, uint32_t usage)
{
    BufferDesc bufferDesc{};
    bufferDesc.size = kBindingBufferSize;
    bufferDesc.usage = usage;
    return device.CreateBuffer(bufferDesc);
}

// A persistent set over MakeUniformStorageLayout.
DescriptorSetHandle CreateUniformStorageSet(IDevice& device, const DescriptorSetLayoutDesc& layout,
                                            BufferHandle uniform, BufferHandle storage)
{
    DescriptorSetDesc setDesc{};
    setDesc.layout = layout;
    DescriptorSetHandle set = device.CreateDescriptorSet(setDesc);
    if (set.IsValid())
    {
        device.UpdateBufferBinding(set, 0, uniform, 0, kBindingBufferSize);
        device.UpdateStorageBufferBinding(set, 1, storage, 0, kBindingBufferSize);
    }
    return set;
}

struct DeclaredResident
{
    MTL::Resource* Resource = nullptr;
    MTL::ResourceUsage Usage = 0;

    bool operator==(const DeclaredResident&) const = default;
};

// Replaces useResources:count:usage: of the compute encoder class while it lives, and records each
// declared resource instead. The driver then does no work, and the records fill a reserved buffer.
class ComputeResidencyRecorder
{
  public:
    explicit ComputeResidencyRecorder(MTL::Device* device)
    {
        NS::AutoreleasePool* pool = NS::AutoreleasePool::alloc()->init();
        MTL::CommandQueue* queue = device->newCommandQueue();
        MTL::ComputeCommandEncoder* encoder = queue->commandBuffer()->computeCommandEncoder();
        m_Method = class_getInstanceMethod(object_getClass(reinterpret_cast<id>(encoder)),
                                           sel_registerName("useResources:count:usage:"));
        encoder->endEncoding();
        queue->release();
        pool->release();
        if (m_Method != nullptr)
        {
            m_Records.reserve(kCapacity);
            s_Active = this;
            m_Original = method_setImplementation(m_Method, reinterpret_cast<IMP>(&Record));
        }
    }

    ~ComputeResidencyRecorder()
    {
        if (m_Method != nullptr)
        {
            method_setImplementation(m_Method, m_Original);
            s_Active = nullptr;
        }
    }

    ComputeResidencyRecorder(const ComputeResidencyRecorder&) = delete;
    ComputeResidencyRecorder& operator=(const ComputeResidencyRecorder&) = delete;

    bool IsArmed() const { return m_Method != nullptr; }
    const std::vector<DeclaredResident>& Records() const { return m_Records; }
    void Clear() { m_Records.clear(); }

  private:
    static constexpr size_t kCapacity = 64;

    static void Record(id, SEL, MTL::Resource* const* resources, NS::UInteger count, MTL::ResourceUsage usage)
    {
        for (NS::UInteger i = 0; i < count && s_Active->m_Records.size() < kCapacity; ++i)
        {
            s_Active->m_Records.push_back({resources[i], usage});
        }
    }

    static inline ComputeResidencyRecorder* s_Active = nullptr;
    Method m_Method = nullptr;
    IMP m_Original = nullptr;
    std::vector<DeclaredResident> m_Records;
};
} // namespace

// The renderer binds the same persistent sets on a new encoder in every pass of every frame. Once one
// encoder has used the command list's resident map, a bind on a later encoder must not allocate.
// Metal wraps the device in its debug class exactly when MTL_DEBUG_LAYER is set before the device
// is created.
static bool MetalDebugLayerLoaded(IDevice& device)
{
    const char* deviceClass = object_getClassName(reinterpret_cast<id>(static_cast<MetalDevice&>(device).GetMTLDevice()));
    return std::string_view(deviceClass).find("Debug") != std::string_view::npos;
}

TEST(MetalDescriptorSets, BindingSetsOnANewComputeEncoderAllocatesNothingOnceWarm)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    if (MetalDebugLayerLoaded(*device))
    {
        GTEST_SKIP() << "the Metal debug layer allocates through the global operator new that the count hooks";
    }
    if (MetalDeviceTestAccess::UsesMetal4(*device))
    {
        GTEST_SKIP() << "Counts useResources declarations; the Metal 4 path declares none, because every allocation "
                        "is in the device residency set. The GE_METAL_DISABLE_METAL4=1 variant runs it";
    }
    const DescriptorSetLayoutDesc layout = MakeUniformStorageLayout();
    PipelineHandle pipeline = CreateUniformStoragePipeline(*device, layout);
    ASSERT_TRUE(pipeline.IsValid());

    constexpr uint32_t kSets = 8;
    std::vector<BufferHandle> buffers;
    std::vector<DescriptorSetHandle> sets;
    ASSERT_TRUE(device->BeginFrame());
    while (sets.size() < kSets)
    {
        buffers.push_back(CreateBindingBuffer(*device, static_cast<uint32_t>(BufferUsage::Uniform)));
        buffers.push_back(CreateBindingBuffer(*device, static_cast<uint32_t>(BufferUsage::Storage)));
        ASSERT_TRUE(buffers[buffers.size() - 2].IsValid() && buffers.back().IsValid());
        sets.push_back(CreateUniformStorageSet(*device, layout, buffers[buffers.size() - 2], buffers.back()));
        ASSERT_TRUE(sets.back().IsValid());
    }

    ComputeResidencyRecorder recorder(static_cast<MetalDevice&>(*device).GetMTLDevice());
    ASSERT_TRUE(recorder.IsArmed());
    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    // Cycle 0 fills the map and the scratch lists for the first time.
    constexpr uint32_t kCycles = 4;
    for (uint32_t cycle = 0; cycle < kCycles; ++cycle)
    {
        cl->SetPipeline(pipeline);
        recorder.Clear();
        uint64_t allocations = 0;
        {
            const GameEngine::Memory::AllocationCountScope scope(GameEngine::Memory::CountWindow::ThisThread);
            for (DescriptorSetHandle set : sets)
            {
                cl->BindDescriptorSet(0, set, pipeline);
            }
            allocations = scope.Count();
        }
        EXPECT_EQ(recorder.Records().size(), 2 * kSets) << "cycle " << cycle << ": each resident is declared once";
        if (cycle > 0)
        {
            EXPECT_EQ(allocations, 0u) << "cycle " << cycle << ": binding " << kSets << " sets allocated "
                                       << allocations << " times";
        }
        // A blit ends the compute encoder, so the next SetPipeline opens a new one.
        cl->CopyBuffer(buffers[1], buffers[3], kBindingBufferSize);
    }
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->FinalizeFrame();
    device->WaitForIdle();

    for (DescriptorSetHandle set : sets)
    {
        device->DestroyDescriptorSet(set);
    }
    for (BufferHandle buffer : buffers)
    {
        device->DestroyBuffer(buffer);
    }
    device->Shutdown();
}

// Metal allocates for each resource that a command buffer declares writable. A pass binds sets whose shaders only
// read their storage buffers and storage images in every frame, so a warm frame must not allocate for them.
TEST(MetalDescriptorSets, BindingReadOnlyStorageAllocatesNothingOnceWarm)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    if (MetalDebugLayerLoaded(*device))
    {
        GTEST_SKIP() << "the Metal debug layer allocates through the global operator new that the count hooks";
    }
    // The pipeline only opens the compute encoder. The binds pass no pipeline, so nothing checks the sets against it.
    PipelineHandle pipeline = CreateUniformStoragePipeline(*device, MakeUniformStorageLayout());
    ASSERT_TRUE(pipeline.IsValid());

    DescriptorSetLayoutDesc layout{};
    DescriptorBinding bufferBinding{};
    bufferBinding.binding = 0;
    bufferBinding.type = DescriptorType::StorageBuffer;
    bufferBinding.shaderStages = kShaderStageCompute;
    bufferBinding.flags = kDescriptorBindingReadOnlyStorage;
    layout.bindings.push_back(bufferBinding);
    DescriptorBinding imageBinding{};
    imageBinding.binding = 1;
    imageBinding.type = DescriptorType::StorageImage;
    imageBinding.shaderStages = kShaderStageCompute;
    imageBinding.storageReadOnly = true;
    layout.bindings.push_back(imageBinding);

    TextureDesc textureDesc{};
    textureDesc.width = 4;
    textureDesc.height = 4;
    textureDesc.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    textureDesc.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::UnorderedAccess);
    constexpr uint32_t kSets = 4;
    std::vector<BufferHandle> buffers;
    std::vector<TextureHandle> textures;
    std::vector<DescriptorSetHandle> sets;
    for (uint32_t i = 0; i < kSets; ++i)
    {
        buffers.push_back(CreateBindingBuffer(*device, static_cast<uint32_t>(BufferUsage::Storage)));
        textures.push_back(device->CreateTexture(textureDesc));
        ASSERT_TRUE(buffers.back().IsValid() && textures.back().IsValid());
        DescriptorSetDesc setDesc{};
        setDesc.layout = layout;
        sets.push_back(device->CreateDescriptorSet(setDesc));
        ASSERT_TRUE(sets.back().IsValid());
        device->UpdateStorageBufferBinding(sets.back(), 0, buffers.back(), 0, kBindingBufferSize);
        device->UpdateStorageImageBinding(sets.back(), 1, textures.back());
    }

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    constexpr uint32_t kMeasuredFrames = 2;
    const uint32_t warmUpFrames = device->GetFramesInFlight();
    for (uint32_t frame = 0; frame < warmUpFrames + kMeasuredFrames; ++frame)
    {
        ASSERT_TRUE(device->BeginFrame());
        cl->Begin();
        cl->SetPipeline(pipeline);
        uint64_t allocations = 0;
        {
            const GameEngine::Memory::AllocationCountScope scope(GameEngine::Memory::CountWindow::ThisThread);
            for (DescriptorSetHandle set : sets)
            {
                cl->BindDescriptorSet(0, set, PipelineHandle{});
            }
            allocations = scope.Count();
        }
        cl->End();
        device->ExecuteCommandLists({cl.get()});
        device->FinalizeFrame();
        if (frame >= warmUpFrames)
        {
            EXPECT_EQ(allocations, 0u) << "frame " << frame << ": binding " << kSets
                                       << " sets of read-only storage allocated " << allocations << " times";
        }
    }
    device->WaitForIdle();

    for (DescriptorSetHandle set : sets)
    {
        device->DestroyDescriptorSet(set);
    }
    for (TextureHandle texture : textures)
    {
        device->DestroyTexture(texture);
    }
    for (BufferHandle buffer : buffers)
    {
        device->DestroyBuffer(buffer);
    }
    device->Shutdown();
}

// A set that declares read-only a storage buffer that the pipeline's shader writes must not be bound with
// that pipeline: the bind declares the buffer with Read usage, so Metal does not order the write.
TEST(MetalDescriptorSetsDeathTest, BindingASetThatDeclaresAWrittenBufferReadOnlyAsserts)
{
#ifdef NDEBUG
    GTEST_SKIP() << "the check runs in debug builds only";
#else
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    DescriptorSetLayoutDesc layout = MakeUniformStorageLayout();
    for (DescriptorBinding& binding : layout.bindings)
    {
        if (binding.type == DescriptorType::StorageBuffer)
        {
            binding.flags |= kDescriptorBindingReadOnlyStorage;
        }
    }
    const PipelineHandle pipeline = CreateUniformStoragePipeline(*device, layout);
    ASSERT_TRUE(pipeline.IsValid());
    DescriptorSetDesc setDesc{};
    setDesc.layout = layout;
    const DescriptorSetHandle set = device->CreateDescriptorSet(setDesc);
    ASSERT_TRUE(set.IsValid());

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    ASSERT_TRUE(device->BeginFrame());
    cl->Begin();
    cl->SetPipeline(pipeline);
    EXPECT_DEATH(cl->BindDescriptorSet(0, set, pipeline), "declares read-only a storage binding");
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->FinalizeFrame();
    device->WaitForIdle();
    device->DestroyDescriptorSet(set);
    device->Shutdown();
#endif
}

// An encoder declares a bound resource when a set first uses it, and again with the union of the usages
// when a set needs more. A known usage declares nothing. A new encoder declares every resident again.
TEST(MetalDescriptorSets, EncoderDeclaresAResidentOnlyWhenItIsNewOrItsUsageGrows)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    if (MetalDeviceTestAccess::UsesMetal4(*device))
    {
        GTEST_SKIP() << "Counts useResources declarations; the Metal 4 path declares none, because every allocation "
                        "is in the device residency set. The GE_METAL_DISABLE_METAL4=1 variant runs it";
    }
    auto& metalDevice = static_cast<MetalDevice&>(*device);
    const DescriptorSetLayoutDesc layout = MakeUniformStorageLayout();
    PipelineHandle pipeline = CreateUniformStoragePipeline(*device, layout);
    ASSERT_TRUE(pipeline.IsValid());

    ASSERT_TRUE(device->BeginFrame());
    BufferHandle shared = CreateBindingBuffer(
        *device, static_cast<uint32_t>(BufferUsage::Uniform) | static_cast<uint32_t>(BufferUsage::Storage));
    BufferHandle storage = CreateBindingBuffer(*device, static_cast<uint32_t>(BufferUsage::Storage));
    BufferHandle uniform = CreateBindingBuffer(*device, static_cast<uint32_t>(BufferUsage::Uniform));
    ASSERT_TRUE(shared.IsValid() && storage.IsValid() && uniform.IsValid());
    DescriptorSetHandle readsShared = CreateUniformStorageSet(*device, layout, shared, storage);
    DescriptorSetHandle writesShared = CreateUniformStorageSet(*device, layout, uniform, shared);
    ASSERT_TRUE(readsShared.IsValid() && writesShared.IsValid());

    ComputeResidencyRecorder recorder(metalDevice.GetMTLDevice());
    ASSERT_TRUE(recorder.IsArmed());
    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    // The test clears the records after SetPipeline, because a new encoder can declare device-address buffers first.
    cl->SetPipeline(pipeline);
    recorder.Clear();
    cl->BindDescriptorSet(0, readsShared, pipeline);
    cl->BindDescriptorSet(0, writesShared, pipeline);
    cl->BindDescriptorSet(0, readsShared, pipeline);
    std::vector<DeclaredResident> declared = recorder.Records();
    cl->CopyBuffer(uniform, storage, kBindingBufferSize);
    cl->SetPipeline(pipeline);
    recorder.Clear();
    cl->BindDescriptorSet(0, readsShared, pipeline);
    declared.insert(declared.end(), recorder.Records().begin(), recorder.Records().end());
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->FinalizeFrame();
    device->WaitForIdle();

    MTL::Resource* sharedResource = metalDevice.GetMetalBuffer(shared)->buffer;
    MTL::Resource* storageResource = metalDevice.GetMetalBuffer(storage)->buffer;
    MTL::Resource* uniformResource = metalDevice.GetMetalBuffer(uniform)->buffer;
    const MTL::ResourceUsage read = MTL::ResourceUsageRead;
    const MTL::ResourceUsage readWrite = MTL::ResourceUsageRead | MTL::ResourceUsageWrite;
    const std::vector<DeclaredResident> expected = {
        {sharedResource, read},       // first encoder, readsShared
        {storageResource, readWrite},
        {uniformResource, read},      // writesShared: the uniform is new and the shared buffer gains Write
        {sharedResource, readWrite},
        {sharedResource, read},       // readsShared again declares nothing; a new encoder declares again
        {storageResource, readWrite},
    };
    EXPECT_EQ(declared, expected);

    device->DestroyDescriptorSet(writesShared);
    device->DestroyDescriptorSet(readsShared);
    device->DestroyBuffer(uniform);
    device->DestroyBuffer(storage);
    device->DestroyBuffer(shared);
    device->Shutdown();
}

// A render pass that draws into one layer of an array texture takes a view of that layer. The texture keeps
// the view: a second pass on the same layer makes no new view, and a pass on another layer makes one.
TEST(MetalRenderPasses, AnAttachmentViewIsMadeOncePerTextureAndRange)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    auto& metal = static_cast<MetalDevice&>(*device);
    TextureDesc layeredDesc{};
    layeredDesc.width = 16;
    layeredDesc.height = 16;
    layeredDesc.arrayLayers = 2;
    layeredDesc.format = static_cast<uint32_t>(TextureFormat::BGRA8_UNORM);
    layeredDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget);
    TextureHandle layered = device->CreateTexture(layeredDesc);
    ASSERT_TRUE(layered.IsValid());

    ASSERT_TRUE(device->BeginFrame());
    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    RenderPassDesc pass{};
    pass.colorTargets[0] = layered;
    pass.colorTargetCount = 1;
    pass.clearColor[0] = true;
    pass.depthTarget = INVALID_TEXTURE_HANDLE;
    pass.clearDepth = false;
    pass.useColorView[0] = true;
    pass.colorViewDesc[0].layerCount = 1;
    const uint64_t before = metal.DebugGetAttachmentViewCreateCount();
    constexpr uint32_t kLayerOrder[] = {1, 1, 0};
    for (uint32_t layer : kLayerOrder)
    {
        pass.colorViewDesc[0].baseLayer = layer;
        cl->BeginRenderPass(pass);
        cl->EndRenderPass();
    }
    const uint64_t made = metal.DebugGetAttachmentViewCreateCount() - before;
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->FinalizeFrame();
    device->WaitForIdle();

    EXPECT_EQ(made, 2u) << "a pass made a new view of a layer that already had one";
    device->DestroyTexture(layered);
    device->Shutdown();
}

// DestroyTexture gives the kept views to the deferred release: a frame in flight can still use a view, so the
// view stays alive after DestroyTexture, and the device releases it when it drains its releases.
TEST(MetalRenderPasses, DestroyTextureReleasesItsAttachmentViewsDeferred)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    auto& metal = static_cast<MetalDevice&>(*device);
    TextureDesc layeredDesc{};
    layeredDesc.width = 16;
    layeredDesc.height = 16;
    layeredDesc.arrayLayers = 2;
    layeredDesc.format = static_cast<uint32_t>(TextureFormat::BGRA8_UNORM);
    layeredDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget);
    TextureHandle layered = device->CreateTexture(layeredDesc);
    ASSERT_TRUE(layered.IsValid());
    MTL::Texture* view = metal.GetOrCreateAttachmentView(layered, metal.GetMetalTexture(layered)->texture->pixelFormat(),
                                                         MTL::TextureType2D, NS::Range(0, 1), NS::Range(1, 1));
    ASSERT_NE(view, nullptr);
    // The test's own reference keeps the view readable after the device releases its reference.
    view->retain();
    const NS::UInteger kept = view->retainCount();
    device->DestroyTexture(layered);
    const NS::UInteger afterDestroy = view->retainCount();
    device->Shutdown();
    const NS::UInteger afterDrain = view->retainCount();
    view->release();

    EXPECT_EQ(afterDestroy, kept) << "DestroyTexture released a view that a frame in flight can still use";
    EXPECT_EQ(afterDrain + 1, kept) << "the device did not release the view of the destroyed texture";
}

namespace
{
// A compute pipeline over `layout` whose shader reads `pushConstantSize` bytes of push constants.
PipelineHandle CreatePushConstantComputePipeline(IDevice& device, const DescriptorSetLayoutDesc& layout,
                                                 const char* glsl, const char* name, uint32_t pushConstantSize)
{
    PipelineDesc desc{};
    desc.type = PipelineType::Compute;
    desc.computeShader = CompileGlsl(glsl, shaderc_compute_shader, name);
    if (desc.computeShader.empty())
    {
        return {};
    }
    desc.descriptorSetLayouts = {layout};
    desc.pushConstantSize = pushConstantSize;
    desc.pushConstantStagesMask = kShaderStageCompute;
    desc.debugName = name;
    return device.CreatePipeline(desc);
}

// Over MakeUniformStorageLayout: copies the value at the address in the push constants to binding 1.
const char* const kReadThroughAddress = R"(
#version 450
#extension GL_EXT_buffer_reference : require
layout(local_size_x = 1) in;
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer SourceRef { uint value; };
layout(set = 0, binding = 1, std430) buffer Out { uint values[]; } uOut;
layout(push_constant) uniform Push { SourceRef source; } uPush;
void main()
{
    uOut.values[0] = uPush.source.value;
}
)";
} // namespace

#if GE_DEBUG_INSTRUMENTATION
// A pass binds one set before each of its draws. The encoder walks the residents of the set at the
// first bind only: the binds after it find the same table with the same residents.
TEST(MetalDescriptorSets, RebindingAnUnchangedSetOnOneEncoderWalksItsResidentsOnce)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    if (static_cast<MetalDevice&>(*device).UsesMetal4())
    {
        device->Shutdown();
        GTEST_SKIP() << "Counts per-encoder useResources declarations; Metal 4 uses a device residency set";
    }
    const DescriptorSetLayoutDesc layout = MakeUniformStorageLayout();
    PipelineHandle pipeline = CreateUniformStoragePipeline(*device, layout);
    ASSERT_TRUE(pipeline.IsValid());

    ASSERT_TRUE(device->BeginFrame());
    BufferHandle uniform = CreateBindingBuffer(*device, static_cast<uint32_t>(BufferUsage::Uniform));
    BufferHandle storage = CreateBindingBuffer(*device, static_cast<uint32_t>(BufferUsage::Storage));
    ASSERT_TRUE(uniform.IsValid() && storage.IsValid());
    DescriptorSetHandle set = CreateUniformStorageSet(*device, layout, uniform, storage);
    ASSERT_TRUE(set.IsValid());

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    const auto& metalList = static_cast<const MetalCommandList&>(*cl);
    cl->Begin();
    cl->SetPipeline(pipeline);
    constexpr uint64_t kBinds = 8;
    constexpr uint64_t kResidents = 2;
    const uint64_t before = metalList.DebugGetResidentLookupCount();
    for (uint64_t i = 0; i < kBinds; ++i)
    {
        cl->BindDescriptorSet(0, set, pipeline);
    }
    const uint64_t lookups = metalList.DebugGetResidentLookupCount() - before;
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->FinalizeFrame();
    device->WaitForIdle();

    EXPECT_EQ(lookups, kResidents);

    device->DestroyDescriptorSet(set);
    device->DestroyBuffer(storage);
    device->DestroyBuffer(uniform);
    device->Shutdown();
}

// Each render-graph pass that dispatches gets its own compute encoder. Only an encoder that can write a
// device-address buffer updates the GPU-driven fence, and an encoder waits on it only after an update.
TEST(MetalGpuDrivenFence, OnlyThePassThatBindsADeviceAddressBufferUpdatesTheFence)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    if (!static_cast<MetalDevice&>(*device).UsesResidencySet())
    {
        GTEST_SKIP() << "the device declares device-address buffers per encoder, so it uses no fence";
    }
    const DescriptorSetLayoutDesc layout = MakeUniformStorageLayout();
    PipelineHandle pipeline = CreateUniformStoragePipeline(*device, layout);
    ASSERT_TRUE(pipeline.IsValid());

    ASSERT_TRUE(device->BeginFrame());
    BufferHandle uniform = CreateBindingBuffer(*device, static_cast<uint32_t>(BufferUsage::Uniform));
    BufferHandle plain = CreateBindingBuffer(*device, static_cast<uint32_t>(BufferUsage::Storage));
    BufferHandle addressed =
        CreateBindingBuffer(*device, static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::ShaderDeviceAddress));
    ASSERT_TRUE(uniform.IsValid() && plain.IsValid() && addressed.IsValid());
    DescriptorSetHandle plainSet = CreateUniformStorageSet(*device, layout, uniform, plain);
    DescriptorSetHandle addressedSet = CreateUniformStorageSet(*device, layout, uniform, addressed);
    ASSERT_TRUE(plainSet.IsValid() && addressedSet.IsValid());

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    const auto& metalList = static_cast<const MetalCommandList&>(*cl);
    cl->Begin();
    constexpr uint32_t kPasses = 4;
    constexpr uint32_t kAddressedPass = 2;
    for (uint32_t pass = 0; pass < kPasses; ++pass)
    {
        cl->BeginEvent("Pass");
        cl->SetPipeline(pipeline);
        cl->BindDescriptorSet(0, pass == kAddressedPass ? addressedSet : plainSet, pipeline);
        cl->Dispatch(1, 1, 1);
        cl->EndEvent();
    }
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->FinalizeFrame();
    device->WaitForIdle();

    EXPECT_EQ(metalList.DebugGetGpuDrivenFenceUpdateCount(), 1u);
    EXPECT_EQ(metalList.DebugGetComputeGpuDrivenFenceWaitCount(), 1u) << "only the pass after the update waits";

    device->DestroyDescriptorSet(addressedSet);
    device->DestroyDescriptorSet(plainSet);
    device->DestroyBuffer(addressed);
    device->DestroyBuffer(plain);
    device->DestroyBuffer(uniform);
    device->Shutdown();
}

// A pass whose shader reaches memory through an address can store through it, so it updates the fence although
// its set binds no device-address buffer. The plain pass after it waits.
TEST(MetalGpuDrivenFence, APassWhoseShaderUsesDeviceAddressesUpdatesTheFence)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    if (!static_cast<MetalDevice&>(*device).UsesResidencySet())
    {
        GTEST_SKIP() << "the device declares device-address buffers per encoder, so it uses no fence";
    }
    const DescriptorSetLayoutDesc layout = MakeUniformStorageLayout();
    PipelineHandle plainPipeline = CreateUniformStoragePipeline(*device, layout);
    PipelineHandle pointerPipeline = CreatePushConstantComputePipeline(*device, layout, kReadThroughAddress,
                                                                       "read-through-address.comp", sizeof(uint64_t));
    ASSERT_TRUE(plainPipeline.IsValid() && pointerPipeline.IsValid());

    ASSERT_TRUE(device->BeginFrame());
    BufferHandle uniform = CreateBindingBuffer(*device, static_cast<uint32_t>(BufferUsage::Uniform));
    BufferHandle plain = CreateBindingBuffer(*device, static_cast<uint32_t>(BufferUsage::Storage));
    BufferHandle addressed =
        CreateBindingBuffer(*device, static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::ShaderDeviceAddress));
    ASSERT_TRUE(uniform.IsValid() && plain.IsValid() && addressed.IsValid());
    DescriptorSetHandle plainSet = CreateUniformStorageSet(*device, layout, uniform, plain);
    ASSERT_TRUE(plainSet.IsValid());
    const uint64_t address = device->GetBufferDeviceAddress(addressed);
    ASSERT_NE(address, 0u);

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    const auto& metalList = static_cast<const MetalCommandList&>(*cl);
    cl->Begin();
    cl->BeginEvent("Pointer");
    cl->SetPipeline(pointerPipeline);
    cl->BindDescriptorSet(0, plainSet, pointerPipeline);
    cl->SetConstants(0, sizeof(address), &address);
    cl->Dispatch(1, 1, 1);
    cl->EndEvent();
    cl->BeginEvent("Plain");
    cl->SetPipeline(plainPipeline);
    cl->BindDescriptorSet(0, plainSet, plainPipeline);
    cl->Dispatch(1, 1, 1);
    cl->EndEvent();
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->FinalizeFrame();
    device->WaitForIdle();

    EXPECT_EQ(metalList.DebugGetGpuDrivenFenceUpdateCount(), 1u) << "the pass that uses device addresses updates";
    EXPECT_EQ(metalList.DebugGetComputeGpuDrivenFenceWaitCount(), 1u) << "the plain pass after it waits";

    device->DestroyDescriptorSet(plainSet);
    device->DestroyBuffer(addressed);
    device->DestroyBuffer(plain);
    device->DestroyBuffer(uniform);
    device->Shutdown();
}

// A fill with a value that is not one repeated byte runs a compute kernel. Into a device-address buffer it
// updates the fence, and the plain pass after it waits.
TEST(MetalGpuDrivenFence, AComputeFillOfADeviceAddressBufferUpdatesTheFence)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    if (!static_cast<MetalDevice&>(*device).UsesResidencySet())
    {
        GTEST_SKIP() << "the device declares device-address buffers per encoder, so it uses no fence";
    }
    const DescriptorSetLayoutDesc layout = MakeUniformStorageLayout();
    PipelineHandle plainPipeline = CreateUniformStoragePipeline(*device, layout);
    ASSERT_TRUE(plainPipeline.IsValid());

    ASSERT_TRUE(device->BeginFrame());
    BufferHandle uniform = CreateBindingBuffer(*device, static_cast<uint32_t>(BufferUsage::Uniform));
    BufferHandle plain = CreateBindingBuffer(*device, static_cast<uint32_t>(BufferUsage::Storage));
    const BufferUsage addressedUsage = BufferUsage::Storage | BufferUsage::ShaderDeviceAddress | BufferUsage::TransferDst;
    BufferHandle addressed = CreateBindingBuffer(*device, static_cast<uint32_t>(addressedUsage));
    ASSERT_TRUE(uniform.IsValid() && plain.IsValid() && addressed.IsValid());
    DescriptorSetHandle plainSet = CreateUniformStorageSet(*device, layout, uniform, plain);
    ASSERT_TRUE(plainSet.IsValid());

    constexpr uint32_t kValue = 0xDEADBEEFu;
    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    const auto& metalList = static_cast<const MetalCommandList&>(*cl);
    cl->Begin();
    cl->FillBuffer(addressed, 0, kBindingBufferSize, kValue);
    cl->BeginEvent("Plain");
    cl->SetPipeline(plainPipeline);
    cl->BindDescriptorSet(0, plainSet, plainPipeline);
    cl->Dispatch(1, 1, 1);
    cl->EndEvent();
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->FinalizeFrame();
    device->WaitForIdle();

    EXPECT_EQ(metalList.DebugGetGpuDrivenFenceUpdateCount(), 1u) << "the fill kernel's encoder updates";
    EXPECT_EQ(metalList.DebugGetComputeGpuDrivenFenceWaitCount(), 1u) << "the plain pass after it waits";

    device->DestroyDescriptorSet(plainSet);
    device->DestroyBuffer(addressed);
    device->DestroyBuffer(plain);
    device->DestroyBuffer(uniform);
    device->Shutdown();
}
#endif

// A pass writes a device-address buffer through a storage binding. Two passes that touch no such buffer
// follow, then a pass reads the buffer through its address, which Metal does not track. The read must see the write.
TEST(MetalGpuDrivenFence, AReadThroughAnAddressSeesAWriteThroughABindingTwoPassesEarlier)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    if (!static_cast<MetalDevice&>(*device).UsesResidencySet())
    {
        device->Shutdown();
        GTEST_SKIP() << "the device does not use the Metal 3 GPU-driven fence";
    }
    const DescriptorSetLayoutDesc layout = MakeUniformStorageLayout();
    PipelineHandle plainPipeline = CreateUniformStoragePipeline(*device, layout);
    ASSERT_TRUE(plainPipeline.IsValid());

    // The store depends on the spin (through a zero mask), so the compiler keeps the loop before it.
    static const char* kWriteThroughBinding = R"(
#version 450
layout(local_size_x = 1) in;
layout(set = 0, binding = 1, std430) buffer Out { uint values[]; } uOut;
layout(push_constant) uniform Push { uint spinIterations; uint value; uint zero; } uPush;
void main()
{
    uint state = 1u;
    for (uint i = 0u; i < uPush.spinIterations; ++i)
    {
        state = state * 1664525u + 1013904223u;
    }
    uOut.values[0] = uPush.value + (state & uPush.zero);
}
)";
    struct WriterConstants
    {
        uint32_t SpinIterations = 2'000'000;
        uint32_t Value = 0;
        uint32_t Zero = 0;
    };
    PipelineHandle writer = CreatePushConstantComputePipeline(*device, layout, kWriteThroughBinding,
                                                              "write-through-binding.comp", sizeof(WriterConstants));
    PipelineHandle reader = CreatePushConstantComputePipeline(*device, layout, kReadThroughAddress,
                                                              "read-through-address.comp", sizeof(uint64_t));
    ASSERT_TRUE(writer.IsValid() && reader.IsValid());

    ASSERT_TRUE(device->BeginFrame());
    BufferHandle uniform = CreateBindingBuffer(*device, static_cast<uint32_t>(BufferUsage::Uniform));
    BufferHandle plain = CreateBindingBuffer(*device, static_cast<uint32_t>(BufferUsage::Storage));
    BufferHandle result = CreateBindingBuffer(*device, static_cast<uint32_t>(BufferUsage::Storage));
    BufferHandle addressed =
        CreateBindingBuffer(*device, static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::ShaderDeviceAddress));
    ASSERT_TRUE(uniform.IsValid() && plain.IsValid() && result.IsValid() && addressed.IsValid());
    DescriptorSetHandle plainSet = CreateUniformStorageSet(*device, layout, uniform, plain);
    DescriptorSetHandle resultSet = CreateUniformStorageSet(*device, layout, uniform, result);
    DescriptorSetHandle addressedSet = CreateUniformStorageSet(*device, layout, uniform, addressed);
    ASSERT_TRUE(plainSet.IsValid() && resultSet.IsValid() && addressedSet.IsValid());
    const uint64_t address = device->GetBufferDeviceAddress(addressed);
    ASSERT_NE(address, 0u);

    WriterConstants constants{};
    constants.Value = 0x5EEDu;
    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    cl->BeginEvent("Write");
    cl->SetPipeline(writer);
    cl->BindDescriptorSet(0, addressedSet, writer);
    cl->SetConstants(0, sizeof(constants), &constants);
    cl->Dispatch(1, 1, 1);
    cl->EndEvent();
    for (const char* name : {"PlainA", "PlainB"})
    {
        cl->BeginEvent(name);
        cl->SetPipeline(plainPipeline);
        cl->BindDescriptorSet(0, plainSet, plainPipeline);
        cl->Dispatch(1, 1, 1);
        cl->EndEvent();
    }
    cl->BeginEvent("Read");
    cl->SetPipeline(reader);
    cl->BindDescriptorSet(0, resultSet, reader);
    cl->SetConstants(0, sizeof(address), &address);
    cl->Dispatch(1, 1, 1);
    cl->EndEvent();
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->FinalizeFrame();
    device->WaitForIdle();

    const uint32_t* mapped = static_cast<const uint32_t*>(device->MapBuffer(result));
    ASSERT_NE(mapped, nullptr);
    EXPECT_EQ(mapped[0], constants.Value);
    device->UnmapBuffer(result);

    device->DestroyDescriptorSet(addressedSet);
    device->DestroyDescriptorSet(resultSet);
    device->DestroyDescriptorSet(plainSet);
    device->DestroyBuffer(addressed);
    device->DestroyBuffer(result);
    device->DestroyBuffer(plain);
    device->DestroyBuffer(uniform);
    device->Shutdown();
}

// An update writes the table in place, so the set keeps its buffer and offset. A bind after the
// update on the same encoder must still declare the resource that the update added.
TEST(MetalDescriptorSets, ASetUpdatedBetweenTwoBindsOnOneEncoderDeclaresItsNewResource)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    auto& metalDevice = static_cast<MetalDevice&>(*device);
    if (metalDevice.UsesMetal4())
    {
        device->Shutdown();
        GTEST_SKIP() << "Counts per-encoder useResources declarations; Metal 4 uses a device residency set";
    }
    const DescriptorSetLayoutDesc layout = MakeUniformStorageLayout();
    PipelineHandle pipeline = CreateUniformStoragePipeline(*device, layout);
    ASSERT_TRUE(pipeline.IsValid());

    ASSERT_TRUE(device->BeginFrame());
    BufferHandle uniform = CreateBindingBuffer(*device, static_cast<uint32_t>(BufferUsage::Uniform));
    BufferHandle storage = CreateBindingBuffer(*device, static_cast<uint32_t>(BufferUsage::Storage));
    BufferHandle added = CreateBindingBuffer(*device, static_cast<uint32_t>(BufferUsage::Storage));
    ASSERT_TRUE(uniform.IsValid() && storage.IsValid() && added.IsValid());
    DescriptorSetHandle set = CreateUniformStorageSet(*device, layout, uniform, storage);
    ASSERT_TRUE(set.IsValid());

    ComputeResidencyRecorder recorder(metalDevice.GetMTLDevice());
    ASSERT_TRUE(recorder.IsArmed());
    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    cl->SetPipeline(pipeline);
    cl->BindDescriptorSet(0, set, pipeline);
    device->UpdateStorageBufferBinding(set, 1, added, 0, kBindingBufferSize);
    recorder.Clear();
    cl->BindDescriptorSet(0, set, pipeline);
    const std::vector<DeclaredResident> declared = recorder.Records();
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->FinalizeFrame();
    device->WaitForIdle();

    const std::vector<DeclaredResident> expected = {
        {metalDevice.GetMetalBuffer(added)->buffer, MTL::ResourceUsageRead | MTL::ResourceUsageWrite},
    };
    EXPECT_EQ(declared, expected);

    device->DestroyDescriptorSet(set);
    device->DestroyBuffer(added);
    device->DestroyBuffer(storage);
    device->DestroyBuffer(uniform);
    device->Shutdown();
}

// A recycled frame slot gives a new transient set the table of an old one: the same buffer and
// offset, and storage with the same history of writes. An encoder that bound the old set must
// still declare the new set's resources. The renderer does not reach this state today: the test pins the clock.
TEST(MetalDescriptorSets, ATransientSetAtARecycledTableDeclaresItsOwnResources)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    auto& metalDevice = static_cast<MetalDevice&>(*device);
    if (metalDevice.UsesMetal4())
    {
        device->Shutdown();
        GTEST_SKIP() << "Counts per-encoder useResources declarations; Metal 4 uses a device residency set";
    }
    const DescriptorSetLayoutDesc layout = MakeUniformStorageLayout();
    PipelineHandle pipeline = CreateUniformStoragePipeline(*device, layout);
    ASSERT_TRUE(pipeline.IsValid());
    BufferHandle uniform = CreateBindingBuffer(*device, static_cast<uint32_t>(BufferUsage::Uniform));
    BufferHandle storage = CreateBindingBuffer(*device, static_cast<uint32_t>(BufferUsage::Storage));
    BufferHandle other = CreateBindingBuffer(*device, static_cast<uint32_t>(BufferUsage::Storage));
    ASSERT_TRUE(uniform.IsValid() && storage.IsValid() && other.IsValid());
    DescriptorSetDesc setDesc{};
    setDesc.layout = layout;
    setDesc.transient = true;

    ComputeResidencyRecorder recorder(metalDevice.GetMTLDevice());
    ASSERT_TRUE(recorder.IsArmed());
    ASSERT_TRUE(device->BeginFrame());
    const DescriptorSetHandle first = device->CreateDescriptorSet(setDesc);
    ASSERT_TRUE(first.IsValid());
    device->UpdateBufferBinding(first, 0, uniform, 0, kBindingBufferSize);
    device->UpdateStorageBufferBinding(first, 1, storage, 0, kBindingBufferSize);
    const MetalDescriptorSet* firstTable = metalDevice.GetMetalDescriptorSet(first);
    ASSERT_NE(firstTable, nullptr);
    const MTL::Buffer* firstBuffer = firstTable->argumentBuffer;
    const size_t firstOffset = firstTable->argumentOffset;
    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    cl->SetPipeline(pipeline);
    cl->BindDescriptorSet(0, first, pipeline);
    device->FinalizeFrame();

    // The list stays open while the frames go round, until a frame recycles the first set's slot.
    DescriptorSetHandle second{};
    for (uint32_t frame = 0; frame < device->GetFramesInFlight() && !second.IsValid(); ++frame)
    {
        ASSERT_TRUE(device->BeginFrame());
        const DescriptorSetHandle candidate = device->CreateDescriptorSet(setDesc);
        ASSERT_TRUE(candidate.IsValid());
        const MetalDescriptorSet* table = metalDevice.GetMetalDescriptorSet(candidate);
        ASSERT_NE(table, nullptr);
        if (table->argumentBuffer == firstBuffer && table->argumentOffset == firstOffset)
        {
            second = candidate;
            break;
        }
        device->FinalizeFrame();
    }
    ASSERT_TRUE(second.IsValid()) << "no frame gave a new set the first set's table";
    device->UpdateBufferBinding(second, 0, uniform, 0, kBindingBufferSize);
    device->UpdateStorageBufferBinding(second, 1, other, 0, kBindingBufferSize);
    recorder.Clear();
    cl->BindDescriptorSet(0, second, pipeline);
    const std::vector<DeclaredResident> declared = recorder.Records();
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->FinalizeFrame();
    device->WaitForIdle();

    const std::vector<DeclaredResident> expected = {
        {metalDevice.GetMetalBuffer(other)->buffer, MTL::ResourceUsageRead | MTL::ResourceUsageWrite},
    };
    EXPECT_EQ(declared, expected);

    device->DestroyBuffer(other);
    device->DestroyBuffer(storage);
    device->DestroyBuffer(uniform);
    device->Shutdown();
}

// The render-pass form of the test above: two draws in one pass, each with its
// own transient set, colour their own half of the target.
TEST(MetalDescriptorSets, TransientSetsInOneRenderPassReadTheirOwnTables)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    static const char* kVert = R"(
#version 450
void main()
{
    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";
    static const char* kFrag = R"(
#version 450
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform Tint { vec4 color; } uTint;
void main()
{
    outColor = uTint.color;
}
)";
    std::vector<uint8_t> vertSpv = CompileGlsl(kVert, shaderc_vertex_shader, "tint.vert");
    std::vector<uint8_t> fragSpv = CompileGlsl(kFrag, shaderc_fragment_shader, "tint.frag");
    ASSERT_FALSE(vertSpv.empty());
    ASSERT_FALSE(fragSpv.empty());

    DescriptorSetLayoutDesc layout{};
    {
        DescriptorBinding tint{};
        tint.binding = 0;
        tint.type = DescriptorType::UniformBuffer;
        tint.shaderStages = kShaderStageFragment;
        layout.bindings.push_back(tint);
    }
    PipelineDesc pipelineDesc{};
    pipelineDesc.type = PipelineType::Graphics;
    pipelineDesc.vertexShader = vertSpv;
    pipelineDesc.pixelShader = fragSpv;
    pipelineDesc.descriptorSetLayouts = {layout};
    pipelineDesc.colorAttachmentFormats = {static_cast<uint32_t>(TextureFormat::BGRA8_UNORM)};
    pipelineDesc.rasterizationState.cullMode = CullModeFlagBits::None;
    pipelineDesc.depthStencilState.depthTestEnable = false;
    pipelineDesc.depthStencilState.depthWriteEnable = false;
    pipelineDesc.debugName = "MetalTransientSetTint";
    PipelineHandle pipeline = device->CreatePipeline(pipelineDesc);
    ASSERT_TRUE(pipeline.IsValid());

    constexpr uint32_t kRtDim = 64;
    TextureDesc rtDesc{};
    rtDesc.width = kRtDim;
    rtDesc.height = kRtDim;
    rtDesc.format = static_cast<uint32_t>(TextureFormat::BGRA8_UNORM);
    rtDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::TransferSrc);
    TextureHandle rt = device->CreateTexture(rtDesc);
    ASSERT_TRUE(rt.IsValid());
    BufferDesc readbackDesc{};
    readbackDesc.size = static_cast<size_t>(kRtDim) * kRtDim * 4;
    readbackDesc.usage = static_cast<uint32_t>(BufferUsage::TransferDst);
    BufferHandle readback = device->CreateBuffer(readbackDesc);
    ASSERT_TRUE(readback.IsValid());

    // The data of each half's Tint uniform buffer (one vec4): the left half red, the right half green.
    const float kColors[2][4] = {{1.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 0.0f, 1.0f}};
    std::vector<BufferHandle> tints;
    std::vector<DescriptorSetHandle> sets;
    ASSERT_TRUE(device->BeginFrame());
    for (const float* color : kColors)
    {
        BufferDesc tintDesc{};
        tintDesc.size = 4 * sizeof(float);
        tintDesc.usage = static_cast<uint32_t>(BufferUsage::Uniform);
        tints.push_back(device->CreateBuffer(tintDesc));
        ASSERT_TRUE(tints.back().IsValid());
        device->UpdateBuffer(tints.back(), 0, tintDesc.size, color);
        DescriptorSetDesc setDesc{};
        setDesc.layout = layout;
        setDesc.transient = true;
        sets.push_back(device->CreateDescriptorSet(setDesc));
        ASSERT_TRUE(sets.back().IsValid());
        device->UpdateBufferBinding(sets.back(), 0, tints.back(), 0, tintDesc.size);
    }

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    RenderPassDesc pass{};
    pass.colorTargets[0] = rt;
    pass.colorTargetCount = 1;
    pass.clearColor[0] = true; // the default clear is blue, which neither draw writes
    pass.depthTarget = INVALID_TEXTURE_HANDLE;
    pass.clearDepth = false;
    cl->BeginRenderPass(pass);
    cl->SetPipeline(pipeline);
    constexpr uint32_t kHalf = kRtDim / 2;
    // Half 1 first. The first set's table starts the page, so the encoder's
    // first bind, which binds the page anew, is a table at a non-zero offset;
    // the second bind only moves the offset.
    constexpr uint32_t kDrawOrder[] = {1, 0};
    for (uint32_t i : kDrawOrder)
    {
        cl->SetViewport(static_cast<float>(i * kHalf), 0.0f, static_cast<float>(kHalf), static_cast<float>(kRtDim));
        cl->SetScissor(i * kHalf, 0, kHalf, kRtDim);
        cl->BindDescriptorSet(0, sets[i], pipeline);
        cl->Draw(3);
    }
    cl->EndRenderPass();
    cl->Barrier(ResourceBarrier::CreateTextureBarrier(rt, ResourceState::RenderTarget, ResourceState::CopySource));
    cl->CopyTextureToBuffer(rt, readback, kRtDim, kRtDim);
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->FinalizeFrame();
    device->WaitForIdle();

    const uint8_t* mapped = static_cast<const uint8_t*>(device->MapBuffer(readback));
    ASSERT_NE(mapped, nullptr);
    for (uint32_t i = 0; i < sets.size(); ++i)
    {
        // BGRA at the centre of half i.
        const uint8_t* pixel = mapped + ((kRtDim / 2) * kRtDim + i * kHalf + kHalf / 2) * 4;
        EXPECT_EQ(pixel[0], 0u) << "B, half " << i;
        EXPECT_EQ(pixel[1], i == 1 ? 255u : 0u) << "G, half " << i;
        EXPECT_EQ(pixel[2], i == 0 ? 255u : 0u) << "R, half " << i;
    }

    device->DestroyBuffer(readback);
    for (BufferHandle tint : tints)
    {
        device->DestroyBuffer(tint);
    }
    device->DestroyTexture(rt);
    device->Shutdown();
}

// A transient set's table lives in its frame slot's arena, which is rewound
// only once that slot comes round again. A command buffer that binds the set
// and waits on the GPU while every other slot serves a frame of transient sets
// must still read its own table when it runs.
TEST(MetalDescriptorSets, TransientTableSurvivesLaterFramesWhileItsCommandBufferWaits)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    const DescriptorSetLayoutDesc layout = MakeLengthLayout();
    PipelineHandle pipeline = CreateLengthPipeline(*device, layout);
    ASSERT_TRUE(pipeline.IsValid());
    SemaphoreHandle gate = device->CreateTimelineSemaphore(0);
    ASSERT_TRUE(gate.IsValid());
    DescriptorSetDesc setDesc{};
    setDesc.layout = layout;
    setDesc.transient = true;
    std::vector<BufferHandle> buffers;

    // An empty frame first, so the held set is created in a slot other than 0.
    ASSERT_TRUE(device->BeginFrame());
    device->FinalizeFrame();

    ASSERT_TRUE(device->BeginFrame());
    constexpr uint32_t kHeldLength = 8;
    const BufferHandle held = CreateZeroedStorageBuffer(*device, kHeldLength);
    ASSERT_TRUE(held.IsValid());
    buffers.push_back(held);
    const DescriptorSetHandle heldSet = device->CreateDescriptorSet(setDesc);
    ASSERT_TRUE(heldSet.IsValid());
    device->UpdateStorageBufferBinding(heldSet, 0, held, 0, kHeldLength * sizeof(uint32_t));
    auto heldList = device->CreateCommandList(IDevice::QueueType::Compute);
    heldList->Begin();
    heldList->SetPipeline(pipeline);
    heldList->BindDescriptorSet(0, heldSet, pipeline);
    heldList->Dispatch(1, 1, 1);
    heldList->End();
    ASSERT_TRUE(device->QueueSubmit(IDevice::QueueType::Compute, {heldList.get()}, {{gate, 1}}, {}));
    device->FinalizeFrame();

    // Every other frame slot serves a frame of transient sets meanwhile. The last of those frames
    // ends by recycling the held slot, which waits for the held dispatch, so the gate opens first.
    auto release = device->CreateCommandList(IDevice::QueueType::Graphics);
    release->Begin();
    release->End();
    constexpr uint32_t kOtherLength = 16;
    constexpr uint32_t kSetsPerFrame = 64;
    for (uint32_t frame = 1; frame < device->GetFramesInFlight(); ++frame)
    {
        ASSERT_TRUE(device->BeginFrame());
        for (uint32_t i = 0; i < kSetsPerFrame; ++i)
        {
            const BufferHandle other = CreateZeroedStorageBuffer(*device, kOtherLength);
            ASSERT_TRUE(other.IsValid());
            buffers.push_back(other);
            const DescriptorSetHandle set = device->CreateDescriptorSet(setDesc);
            ASSERT_TRUE(set.IsValid());
            device->UpdateStorageBufferBinding(set, 0, other, 0, kOtherLength * sizeof(uint32_t));
        }
        if (frame + 1 == device->GetFramesInFlight())
        {
            ASSERT_TRUE(device->QueueSubmit(IDevice::QueueType::Graphics, {release.get()}, {}, {{gate, 1}}));
        }
        device->FinalizeFrame();
    }
    device->WaitForIdle();

    const uint32_t* mapped = static_cast<const uint32_t*>(device->MapBuffer(held));
    ASSERT_NE(mapped, nullptr);
    EXPECT_EQ(mapped[0], kHeldLength) << "the held dispatch did not read its own table";

    for (BufferHandle buffer : buffers)
    {
        device->DestroyBuffer(buffer);
    }
    device->DestroySemaphore(gate);
    device->Shutdown();
}

namespace
{
// Per pixel of a kA2cDim x kA2cDim target at 4 samples: bit k set when sample k took the depth the
// alpha-to-coverage pass wrote.
struct A2cCoverage
{
    std::vector<uint8_t> SampleBits;
    bool Ok = false;
    std::string Why;
};

constexpr uint32_t kA2cDim = 16;
constexpr uint32_t kA2cSamples = 4;

// Writes depth 0.5 over the whole target through a pipeline with alpha-to-coverage on, whose fragment
// stage writes an alpha that rises across the columns (and steps by row) at location 0: into a pass with
// a colour target (`withColourTarget`), or into a depth-only pass whose pipeline declares no colour
// attachment, as a depth prepass head does. Then four probe passes, one per sample, read the coverage
// back: each draws depth 0.25 against that depth (Greater, reverse-Z: it passes only where the first pass
// wrote nothing) into a cleared multisampled colour target with gl_SampleMask = 1 << k, and resolves it.
// A resolved texel that stayed black means sample k held the written depth.
A2cCoverage RenderAlphaToCoverageDepth(IDevice& device, bool withColourTarget)
{
    A2cCoverage out{};
    static const char* kWriterVert = R"(
#version 450
void main()
{
    const vec2 p[3] = vec2[3](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    gl_Position = vec4(p[gl_VertexIndex], 0.5, 1.0);
}
)";
    static const char* kProbeVert = R"(
#version 450
void main()
{
    const vec2 p[3] = vec2[3](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    gl_Position = vec4(p[gl_VertexIndex], 0.25, 1.0);
}
)";
    // 0 at the left edge, opaque at the right; the row adds a quarter step so neighbouring rows land on
    // different coverage levels.
    static const char* kWriterFrag = R"(
#version 450
layout(location = 0) out vec4 oColor;
void main()
{
    float a = (floor(gl_FragCoord.x) + 0.25 * mod(floor(gl_FragCoord.y), 4.0)) / 15.0;
    oColor = vec4(1.0, 1.0, 1.0, clamp(a, 0.0, 1.0));
}
)";
    const std::vector<uint8_t> writerVs = CompileGlsl(kWriterVert, shaderc_vertex_shader, "a2c-writer.vert");
    const std::vector<uint8_t> probeVs = CompileGlsl(kProbeVert, shaderc_vertex_shader, "a2c-probe.vert");
    const std::vector<uint8_t> writerFs = CompileGlsl(kWriterFrag, shaderc_fragment_shader, "a2c-writer.frag");
    std::vector<uint8_t> probeFs[kA2cSamples];
    for (uint32_t k = 0; k < kA2cSamples; ++k)
    {
        const std::string src = "#version 450\nlayout(location = 0) out vec4 oColor;\nvoid main()\n{\n"
                                "    gl_SampleMask[0] = " + std::to_string(1u << k) + ";\n"
                                "    oColor = vec4(1.0);\n}\n";
        probeFs[k] = CompileGlsl(src.c_str(), shaderc_fragment_shader, "a2c-probe.frag");
    }
    if (writerVs.empty() || probeVs.empty() || writerFs.empty() || probeFs[kA2cSamples - 1].empty())
        return out;

    TextureDesc depthDesc{};
    depthDesc.width = kA2cDim;
    depthDesc.height = kA2cDim;
    depthDesc.sampleCount = kA2cSamples;
    depthDesc.format = static_cast<uint32_t>(TextureFormat::D32_FLOAT);
    depthDesc.usage = static_cast<uint32_t>(TextureUsage::DepthStencil);
    TextureDesc msColourDesc = depthDesc;
    msColourDesc.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    msColourDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget);
    TextureDesc resolveDesc = msColourDesc;
    resolveDesc.sampleCount = 1;
    resolveDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::TransferSrc);
    const TextureHandle depth = device.CreateTexture(depthDesc);
    const TextureHandle writerColour = device.CreateTexture(msColourDesc);
    const TextureHandle probeColour = device.CreateTexture(msColourDesc);
    TextureHandle resolves[kA2cSamples];
    BufferHandle readbacks[kA2cSamples];
    for (uint32_t k = 0; k < kA2cSamples; ++k)
    {
        resolves[k] = device.CreateTexture(resolveDesc);
        readbacks[k] = device.CreateReadbackBuffer(static_cast<size_t>(kA2cDim) * kA2cDim * 4);
    }

    PipelineDesc writer{};
    writer.type = PipelineType::Graphics;
    writer.vertexShader = writerVs;
    writer.pixelShader = writerFs;
    if (withColourTarget)
        writer.colorAttachmentFormats = {static_cast<uint32_t>(TextureFormat::RGBA8_UNORM)};
    writer.depthAttachmentFormat = static_cast<uint32_t>(TextureFormat::D32_FLOAT);
    writer.rasterizationSamples = kA2cSamples;
    writer.rasterizationState.cullMode = CullModeFlagBits::None;
    writer.depthStencilState.depthTestEnable = true;
    writer.depthStencilState.depthWriteEnable = true;
    writer.depthStencilState.depthCompareOp = CompareOp::Always;
    writer.colorBlendState.alphaToCoverageEnable = true;
    writer.debugName = withColourTarget ? "A2cWriterColourAndDepth" : "A2cWriterDepthOnly";
    const PipelineHandle writerPipeline = device.CreatePipeline(writer);

    PipelineHandle probePipelines[kA2cSamples];
    for (uint32_t k = 0; k < kA2cSamples; ++k)
    {
        PipelineDesc probe{};
        probe.type = PipelineType::Graphics;
        probe.vertexShader = probeVs;
        probe.pixelShader = probeFs[k];
        probe.colorAttachmentFormats = {static_cast<uint32_t>(TextureFormat::RGBA8_UNORM)};
        probe.depthAttachmentFormat = static_cast<uint32_t>(TextureFormat::D32_FLOAT);
        probe.rasterizationSamples = kA2cSamples;
        probe.rasterizationState.cullMode = CullModeFlagBits::None;
        probe.depthStencilState.depthTestEnable = true;
        probe.depthStencilState.depthWriteEnable = false;
        probe.depthStencilState.depthCompareOp = CompareOp::Greater;
        probe.debugName = "A2cProbe";
        probePipelines[k] = device.CreatePipeline(probe);
    }

    bool valid = depth.IsValid() && writerColour.IsValid() && probeColour.IsValid() && writerPipeline.IsValid();
    for (uint32_t k = 0; k < kA2cSamples; ++k)
        valid = valid && resolves[k].IsValid() && readbacks[k].IsValid() && probePipelines[k].IsValid();
    if (!valid)
    {
        out.Why = std::string("not created:") + (depth.IsValid() ? "" : " depth") + (writerColour.IsValid() ? "" : " writerColour") +
                  (probeColour.IsValid() ? "" : " probeColour") + (writerPipeline.IsValid() ? "" : " writerPipeline") +
                  (resolves[0].IsValid() ? "" : " resolve") + (readbacks[0].IsValid() ? "" : " readback") +
                  (probePipelines[0].IsValid() ? "" : " probePipeline");
    }
    if (valid)
    {
        auto cl = device.CreateCommandList(IDevice::QueueType::Graphics);
        cl->Begin();
        RenderPassDesc writePass{};
        if (withColourTarget)
        {
            writePass.colorTargets[0] = writerColour;
            writePass.colorTargetCount = 1;
            writePass.clearColor[0] = true;
        }
        writePass.depthTarget = depth;
        writePass.clearDepth = true;
        writePass.clearDepthValue = 0.0f;
        writePass.depthLoadOp = RenderPassDesc::LoadOp::Clear;
        writePass.depthStoreOp = RenderPassDesc::StoreOp::Store;
        cl->BeginRenderPass(writePass);
        cl->SetPipeline(writerPipeline);
        cl->SetViewport(0.0f, 0.0f, static_cast<float>(kA2cDim), static_cast<float>(kA2cDim));
        cl->SetScissor(0, 0, kA2cDim, kA2cDim);
        cl->Draw(3);
        cl->EndRenderPass();
        cl->Barrier(ResourceBarrier::CreateTextureBarrier(depth, ResourceState::DepthWrite, ResourceState::DepthRead));
        for (uint32_t k = 0; k < kA2cSamples; ++k)
        {
            // Each probe pass clears and writes the colour target the previous one wrote.
            cl->Barrier(ResourceBarrier::CreateTextureBarrier(probeColour, ResourceState::RenderTarget,
                                                              ResourceState::RenderTarget));
            RenderPassDesc probePass{};
            probePass.colorTargets[0] = probeColour;
            probePass.resolveColorTargets[0] = resolves[k];
            probePass.colorTargetCount = 1;
            probePass.clearColor[0] = true;
            probePass.clearColorValue[0].r = probePass.clearColorValue[0].g = probePass.clearColorValue[0].b = 0.0f;
            probePass.clearColorValue[0].a = 0.0f;
            probePass.depthTarget = depth;
            probePass.clearDepth = false;
            probePass.depthLoadOp = RenderPassDesc::LoadOp::Load;
            probePass.depthStoreOp = RenderPassDesc::StoreOp::Store;
            probePass.depthReadOnly = true;
            cl->BeginRenderPass(probePass);
            cl->SetPipeline(probePipelines[k]);
            cl->SetViewport(0.0f, 0.0f, static_cast<float>(kA2cDim), static_cast<float>(kA2cDim));
            cl->SetScissor(0, 0, kA2cDim, kA2cDim);
            cl->Draw(3);
            cl->EndRenderPass();
            cl->Barrier(ResourceBarrier::CreateTextureBarrier(resolves[k], ResourceState::RenderTarget, ResourceState::CopySource));
            cl->CopyTextureToBuffer(resolves[k], readbacks[k], kA2cDim, kA2cDim);
        }
        cl->End();
        device.ExecuteCommandLists({cl.get()});
        device.WaitForIdle();

        out.SampleBits.assign(static_cast<size_t>(kA2cDim) * kA2cDim, 0u);
        out.Ok = true;
        for (uint32_t k = 0; k < kA2cSamples; ++k)
        {
            const uint8_t* mapped = static_cast<const uint8_t*>(device.MapBuffer(readbacks[k]));
            if (!mapped)
            {
                out.Ok = false;
                out.Why = "readback not mapped";
                break;
            }
            for (size_t i = 0; i < out.SampleBits.size(); ++i)
                out.SampleBits[i] |= mapped[i * 4] == 0u ? static_cast<uint8_t>(1u << k) : 0u;
        }
    }

    for (uint32_t k = 0; k < kA2cSamples; ++k)
    {
        if (probePipelines[k].IsValid())
            device.DestroyPipeline(probePipelines[k]);
        if (readbacks[k].IsValid())
            device.DestroyBuffer(readbacks[k]);
        if (resolves[k].IsValid())
            device.DestroyTexture(resolves[k]);
    }
    if (writerPipeline.IsValid())
        device.DestroyPipeline(writerPipeline);
    device.DestroyTexture(probeColour);
    device.DestroyTexture(writerColour);
    device.DestroyTexture(depth);
    return out;
}

void ExpectDepthOnlyAlphaToCoverageMatchesColour(IDevice& device, const char* backend)
{
    const A2cCoverage colour = RenderAlphaToCoverageDepth(device, /*withColourTarget=*/true);
    const A2cCoverage depthOnly = RenderAlphaToCoverageDepth(device, /*withColourTarget=*/false);
    ASSERT_TRUE(colour.Ok) << backend << ": " << colour.Why;
    ASSERT_TRUE(depthOnly.Ok) << backend << ": " << depthOnly.Why;
    size_t partial = 0;
    size_t differing = 0;
    for (size_t i = 0; i < colour.SampleBits.size(); ++i)
    {
        partial += colour.SampleBits[i] != 0u && colour.SampleBits[i] != 0xFu ? 1u : 0u;
        differing += colour.SampleBits[i] != depthOnly.SampleBits[i] ? 1u : 0u;
    }
    EXPECT_GT(partial, colour.SampleBits.size() / 4)
        << backend << ": with a colour target, alpha-to-coverage left too few pixels partially covered to compare";
    EXPECT_EQ(differing, 0u) << backend << ": of " << colour.SampleBits.size()
                             << " pixels, these keep different samples with no colour target";
}
} // namespace

// Terrain grass's alpha-to-coverage blades draw a depth-only head in the camera prepass (#2433): its
// fragment stage writes the colour draw's alpha at location 0 into a pass with no colour target, and its
// pipeline enables alpha-to-coverage. That holds only if the device turns the alpha of output 0 into the
// sample mask whether or not a colour attachment is bound. Every pixel keeps the same samples either way,
// and a quarter or more of them are partially covered (an alpha the device ignored would cover them all).
// On Metal here; on Vulkan in the next test, so a pass says which backends ran.
TEST(MetalSpirvPipeline, DepthOnlyAlphaToCoverageKeepsTheSamplesAColourTargetKeeps)
{
    auto metal = CreateHeadlessMetalDevice();
    if (!metal)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    ExpectDepthOnlyAlphaToCoverageMatchesColour(*metal, "Metal");
    metal->Shutdown();
}

// The same on Vulkan (MoltenVK on a Mac). Skips when no Vulkan device is created, rather than passing.
TEST(MetalSpirvPipeline, DepthOnlyAlphaToCoverageKeepsTheSamplesAColourTargetKeepsOnVulkan)
{
    DeviceDesc vulkanDesc{};
    vulkanDesc.preferredAPI = GraphicsAPI::Vulkan;
    vulkanDesc.enableSwapchain = false;
    vulkanDesc.enableDynamicRendering = true;
    auto vulkan = DeviceFactory::CreateDevice(vulkanDesc);
    if (!vulkan || !vulkan->Initialize(vulkanDesc) || vulkan->GetAPI() != GraphicsAPI::Vulkan)
    {
        GTEST_SKIP() << "no Vulkan device on this machine";
    }
    ExpectDepthOnlyAlphaToCoverageMatchesColour(*vulkan, "Vulkan");
    vulkan->Shutdown();
}

#endif // RENDERING_HAS_SHADERC

// The renderer creates a transient descriptor set for every material bind in
// every frame, so creating one must cost no Metal allocation once every frame
// slot has served a frame of that size.
TEST(MetalDescriptorSets, TransientSetsAllocateNoMetalMemoryOnceWarm)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    MTL::Device* metalDevice = static_cast<MetalDevice*>(device.get())->GetMTLDevice();

    BufferDesc uniformDesc{};
    uniformDesc.size = 256;
    uniformDesc.usage = static_cast<uint32_t>(BufferUsage::Uniform);
    BufferHandle uniform = device->CreateBuffer(uniformDesc);
    ASSERT_TRUE(uniform.IsValid());
    BufferDesc storageDesc{};
    storageDesc.size = 1024;
    storageDesc.usage = static_cast<uint32_t>(BufferUsage::Storage);
    BufferHandle storage = device->CreateBuffer(storageDesc);
    ASSERT_TRUE(storage.IsValid());

    DescriptorSetDesc setDesc{};
    setDesc.transient = true;
    {
        DescriptorBinding uniformBinding{};
        uniformBinding.binding = 0;
        uniformBinding.type = DescriptorType::UniformBuffer;
        uniformBinding.shaderStages = kShaderStageFragment;
        setDesc.layout.bindings.push_back(uniformBinding);
        DescriptorBinding storageBinding{};
        storageBinding.binding = 1;
        storageBinding.type = DescriptorType::StorageBuffer;
        storageBinding.shaderStages = kShaderStageFragment;
        setDesc.layout.bindings.push_back(storageBinding);
    }

    // More tables than one arena page holds, so the warm state spans pages.
    constexpr uint32_t kSetsPerFrame = 1500;
    constexpr uint32_t kMeasuredFrames = 3;
    const uint32_t warmUpFrames = device->GetFramesInFlight();
    for (uint32_t frame = 0; frame < warmUpFrames + kMeasuredFrames; ++frame)
    {
        ASSERT_TRUE(device->BeginFrame());
        const size_t allocatedBefore = metalDevice->currentAllocatedSize();
        for (uint32_t i = 0; i < kSetsPerFrame; ++i)
        {
            DescriptorSetHandle set = device->CreateDescriptorSet(setDesc);
            ASSERT_TRUE(set.IsValid());
            device->UpdateBufferBinding(set, 0, uniform, 0, uniformDesc.size);
            device->UpdateStorageBufferBinding(set, 1, storage, 0, storageDesc.size);
        }
        const size_t allocatedAfter = metalDevice->currentAllocatedSize();
        device->FinalizeFrame();
        if (frame >= warmUpFrames)
        {
            EXPECT_LE(allocatedAfter, allocatedBefore)
                << "frame " << frame << ": " << kSetsPerFrame << " transient sets allocated "
                << allocatedAfter - allocatedBefore << " bytes of Metal memory";
        }
    }

    device->WaitForIdle();
    device->DestroyBuffer(storage);
    device->DestroyBuffer(uniform);
    device->Shutdown();
}

// The device computes the argument-buffer layout of a set layout once. Later sets made from that
// layout allocate nothing for it.
TEST(MetalDescriptorSets, TransientSetsFromOneLayoutAllocateNothingOnceWarm)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    if (MetalDebugLayerLoaded(*device))
    {
        GTEST_SKIP() << "the Metal debug layer allocates through the global operator new that the count hooks";
    }
    // More bindings than a layout keeps inline, and fewer slots than a set's residents keep inline.
    DescriptorSetDesc setDesc{};
    setDesc.transient = true;
    for (uint32_t binding = 0; binding < 6; ++binding)
    {
        DescriptorBinding bufferBinding{};
        bufferBinding.binding = binding;
        bufferBinding.type = binding % 2 == 0 ? DescriptorType::UniformBuffer : DescriptorType::StorageBuffer;
        bufferBinding.shaderStages = kShaderStageFragment;
        setDesc.layout.bindings.push_back(bufferBinding);
    }

    constexpr uint32_t kSetsPerFrame = 64;
    constexpr uint32_t kMeasuredFrames = 2;
    const uint32_t warmUpFrames = device->GetFramesInFlight();
    for (uint32_t frame = 0; frame < warmUpFrames + kMeasuredFrames; ++frame)
    {
        ASSERT_TRUE(device->BeginFrame());
        uint64_t allocations = 0;
        {
            const GameEngine::Memory::AllocationCountScope scope(GameEngine::Memory::CountWindow::ThisThread);
            for (uint32_t i = 0; i < kSetsPerFrame; ++i)
            {
                ASSERT_TRUE(device->CreateDescriptorSet(setDesc).IsValid());
            }
            allocations = scope.Count();
        }
        device->FinalizeFrame();
        if (frame >= warmUpFrames)
        {
            EXPECT_EQ(allocations, 0u) << "frame " << frame << ": " << kSetsPerFrame << " transient sets allocated "
                                       << allocations << " times";
        }
    }
    device->WaitForIdle();
    device->Shutdown();
}

// A pass creates, writes and binds the same transient sets in every frame. The residents and the
// name of a set use storage that an earlier frame's set released, so a warm frame allocates nothing.
TEST(MetalDescriptorSets, TransientSetsWithManySlotsAndALongNameAllocateNothingOnceWarm)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    if (MetalDebugLayerLoaded(*device))
    {
        GTEST_SKIP() << "the Metal debug layer allocates through the global operator new that the count hooks";
    }
    // More slots than a set keeps its residents inline, and a name longer than a short string keeps inline.
    constexpr uint32_t kBindings = 12;
    DescriptorSetDesc setDesc{};
    setDesc.transient = true;
    setDesc.debugName = "MetalDescriptorSets.TransientSetWithTwelveBufferSlots";
    std::vector<BufferHandle> buffers;
    std::vector<DescriptorWrite> writes;
    for (uint32_t binding = 0; binding < kBindings; ++binding)
    {
        const bool uniform = binding % 2 == 0;
        DescriptorBinding layoutBinding{};
        layoutBinding.binding = binding;
        layoutBinding.type = uniform ? DescriptorType::UniformBuffer : DescriptorType::StorageBuffer;
        layoutBinding.shaderStages = kShaderStageCompute;
        setDesc.layout.bindings.push_back(layoutBinding);
        buffers.push_back(CreateBindingBuffer(
            *device, static_cast<uint32_t>(uniform ? BufferUsage::Uniform : BufferUsage::Storage)));
        ASSERT_TRUE(buffers.back().IsValid());
        DescriptorWrite write{};
        write.Binding = binding;
        write.Type = layoutBinding.type;
        write.Buffer = buffers.back();
        write.Range = kBindingBufferSize;
        writes.push_back(write);
    }

    constexpr uint32_t kSetsPerFrame = 8;
    constexpr uint32_t kMeasuredFrames = 2;
    const uint32_t warmUpFrames = device->GetFramesInFlight();
    for (uint32_t frame = 0; frame < warmUpFrames + kMeasuredFrames; ++frame)
    {
        ASSERT_TRUE(device->BeginFrame());
        auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
        cl->Begin();
        uint64_t allocations = 0;
        {
            const GameEngine::Memory::AllocationCountScope scope(GameEngine::Memory::CountWindow::ThisThread);
            for (uint32_t i = 0; i < kSetsPerFrame; ++i)
            {
                const DescriptorSetHandle set = device->CreateDescriptorSet(setDesc);
                ASSERT_TRUE(set.IsValid());
                device->WriteDescriptorSet(set, writes);
                // No encoder is open, so the bind only rebuilds the compact residents of the set.
                cl->BindDescriptorSet(0, set, PipelineHandle{});
            }
            allocations = scope.Count();
        }
        cl->End();
        device->ExecuteCommandLists({cl.get()});
        device->FinalizeFrame();
        if (frame >= warmUpFrames)
        {
            EXPECT_EQ(allocations, 0u) << "frame " << frame << ": " << kSetsPerFrame
                                       << " transient sets with " << kBindings << " slots allocated "
                                       << allocations << " times";
        }
    }
    device->WaitForIdle();
    for (BufferHandle buffer : buffers)
    {
        device->DestroyBuffer(buffer);
    }
    device->Shutdown();
}

// --- GPU timestamp spans (MetalQueryPool + MetalCommandList) ---------------
//
// Apple GPUs sample counters only at encoder stage boundaries, so a timing
// span can only ever name the encoder(s) that carry the bracketed work. These
// pin that mapping: a span must sample ITS OWN encoder's boundaries (a span
// whose begin lands on the PREVIOUS encoder's end reports the gap since that
// encoder instead of its own work), and two spans that share one encoder must
// be reported as one measurement rather than two.

namespace
{
struct SpanResult
{
    uint32_t BeginQuery = ~0u;
    uint32_t EndQuery = ~0u;
    uint32_t BeginUnit = IQueryPool::kInvalidTimestampUnit;
    uint32_t EndUnit = IQueryPool::kInvalidTimestampUnit;
    uint64_t BeginTicks = 0;
    uint64_t EndTicks = 0;
    bool Resolved = false;
};

// Reads the ticks of the two timestamps of `span` from `pool`, and the encoder that each timestamp samples.
// `span.Resolved` is true only when the two timestamps are available.
void ResolveSpan(IQueryPool& pool, SpanResult& span)
{
    QueryResult begin{};
    QueryResult end{};
    span.Resolved = pool.GetTimestampResult(span.BeginQuery, begin) && begin.Available &&
                    pool.GetTimestampResult(span.EndQuery, end) && end.Available;
    span.BeginTicks = begin.Value;
    span.EndTicks = end.Value;
    span.BeginUnit = pool.GetTimestampUnitId(span.BeginQuery);
    span.EndUnit = pool.GetTimestampUnitId(span.EndQuery);
}
} // namespace

class MetalTimestampSpans : public ::testing::Test
{
private:
    // Keep autoreleased encoder descriptors and their sample buffers within one test.
    NS::SharedPtr<NS::AutoreleasePool> m_AutoreleasePool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
};

TEST_F(MetalTimestampSpans, SpanSamplesItsOwnEncoderBoundaries)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    IQueryPool* pool = device->GetQueryPool();
    if (pool == nullptr || !pool->IsValid())
    {
        GTEST_SKIP() << "device has no timestamp query pool";
    }
    EXPECT_EQ(pool->GetTimestampSemantics(), TimestampSemantics::EncoderSpan)
        << "stage-boundary sampling can only time whole encoders";

    constexpr size_t kSize = 256;
    BufferDesc bd{};
    bd.size = kSize;
    bd.usage = static_cast<uint32_t>(BufferUsage::TransferSrc | BufferUsage::TransferDst);
    BufferHandle src = device->CreateBuffer(bd);
    BufferHandle dst = device->CreateBuffer(bd);
    ASSERT_TRUE(src.IsValid());
    ASSERT_TRUE(dst.IsValid());

    TextureDesc td{};
    td.width = 32;
    td.height = 32;
    td.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    td.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource);
    TextureHandle rt = device->CreateTexture(td);
    ASSERT_TRUE(rt.IsValid());

#if RENDERING_HAS_SHADERC
    const PipelineHandle pipeline = CreateCellQuadPipeline(*device, TextureFormat::RGBA8_UNORM, false);
    ASSERT_TRUE(pipeline.IsValid());
#else
    GTEST_SKIP() << "shaderc is required to issue render work for the encoder timestamp test";
#endif
    const uint32_t slot = device->GetFrameIndex();
    pool->BeginFrame(slot);

    SpanResult copySpan;
    SpanResult drawSpan;
    SpanResult sharedA;
    SpanResult sharedB;

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();

    // Span 1: one blit encoder of its own.
    copySpan.BeginQuery = pool->WriteTimestamp(cl.get(), TimestampPoint::SpanBegin);
    cl->CopyBuffer(src, dst, kSize);
    copySpan.EndQuery = pool->WriteTimestamp(cl.get(), TimestampPoint::SpanEnd);

    // Span 2: a render pass, which forces a different (render) encoder.
    drawSpan.BeginQuery = pool->WriteTimestamp(cl.get(), TimestampPoint::SpanBegin);
    RenderPassDesc pass{};
    pass.colorTargets[0] = rt;
    pass.colorTargetCount = 1;
    pass.clearColor[0] = true;
    pass.depthTarget = INVALID_TEXTURE_HANDLE;
    pass.clearDepth = false;
    cl->BeginRenderPass(pass);
#if RENDERING_HAS_SHADERC
    cl->SetPipeline(pipeline);
    cl->SetViewport(0.0f, 0.0f, 32.0f, 32.0f);
    cl->SetScissor(0, 0, 32, 32);
    cl->Draw(3);
#endif
    cl->EndRenderPass();
    drawSpan.EndQuery = pool->WriteTimestamp(cl.get(), TimestampPoint::SpanEnd);

    // Spans 3 and 4: two copies with nothing between them, so Metal keeps one
    // blit encoder open across both — one measurement, two spans.
    sharedA.BeginQuery = pool->WriteTimestamp(cl.get(), TimestampPoint::SpanBegin);
    cl->CopyBuffer(src, dst, kSize);
    sharedA.EndQuery = pool->WriteTimestamp(cl.get(), TimestampPoint::SpanEnd);
    sharedB.BeginQuery = pool->WriteTimestamp(cl.get(), TimestampPoint::SpanBegin);
    cl->CopyBuffer(src, dst, kSize);
    sharedB.EndQuery = pool->WriteTimestamp(cl.get(), TimestampPoint::SpanEnd);

    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->WaitForIdle();

    // The slot's work is complete, so collecting it resolves without stalling.
    pool->BeginFrame(slot);

    ResolveSpan(*pool, copySpan);
    ResolveSpan(*pool, drawSpan);
    ResolveSpan(*pool, sharedA);
    ResolveSpan(*pool, sharedB);

    ASSERT_TRUE(copySpan.Resolved) << "timestamps were not written back";
    ASSERT_TRUE(drawSpan.Resolved);
    ASSERT_TRUE(sharedA.Resolved);
    ASSERT_TRUE(sharedB.Resolved);

    // Each span's two ends must name the SAME encoder: its own.
    EXPECT_NE(copySpan.BeginUnit, IQueryPool::kInvalidTimestampUnit);
    EXPECT_EQ(copySpan.BeginUnit, copySpan.EndUnit);
    EXPECT_NE(drawSpan.BeginUnit, IQueryPool::kInvalidTimestampUnit);
    EXPECT_EQ(drawSpan.BeginUnit, drawSpan.EndUnit)
        << "a span's begin must sample its own encoder's start, not the previous encoder's end";
    // ... and the render pass is a different encoder from the copy.
    EXPECT_NE(copySpan.BeginUnit, drawSpan.BeginUnit);

    // Spans that shared one encoder are one measurement, reported identically.
    EXPECT_EQ(sharedA.BeginUnit, sharedA.EndUnit);
    EXPECT_EQ(sharedA.BeginUnit, sharedB.BeginUnit);
    EXPECT_EQ(sharedA.EndUnit, sharedB.EndUnit);
    EXPECT_EQ(sharedA.EndTicks - sharedA.BeginTicks, sharedB.EndTicks - sharedB.BeginTicks);
    // The span whose copy joined the encoder another span opened is charged
    // that encoder, never zero: its begin binds to the encoder's start, not to
    // the end boundary its end also reads.
    EXPECT_GT(sharedB.EndTicks - sharedB.BeginTicks, 0u);

    // Monotonic within a span. No check compares the ticks of two encoders: the copy and
    // the render pass share no resource, so the GPU can run the render pass first.
    EXPECT_GE(copySpan.EndTicks, copySpan.BeginTicks);
    EXPECT_GE(drawSpan.EndTicks, drawSpan.BeginTicks);

    // The GPU profiler reads the work of a span through GetTimestampSpanTicks. The three encoder
    // spans add up to the span of the whole command buffer, so each encoder is in one span only.
    uint64_t copyTicks = 0;
    uint64_t drawTicks = 0;
    uint64_t sharedTicks = 0;
    uint64_t commandBufferTicks = 0;
    ASSERT_TRUE(pool->GetTimestampSpanTicks(copySpan.BeginQuery, copySpan.EndQuery, copyTicks));
    ASSERT_TRUE(pool->GetTimestampSpanTicks(drawSpan.BeginQuery, drawSpan.EndQuery, drawTicks));
    ASSERT_TRUE(pool->GetTimestampSpanTicks(sharedA.BeginQuery, sharedA.EndQuery, sharedTicks));
    ASSERT_TRUE(pool->GetTimestampSpanTicks(copySpan.BeginQuery, sharedB.EndQuery, commandBufferTicks));
    EXPECT_EQ(commandBufferTicks, copyTicks + drawTicks + sharedTicks)
        << "a span must be charged the work of its own encoder, not of the encoder next to it";

#if RENDERING_HAS_SHADERC
    device->DestroyPipeline(pipeline);
#endif
    device->DestroyTexture(rt);
    device->DestroyBuffer(src);
    device->DestroyBuffer(dst);
    device->Shutdown();
}

// A span over several encoders must be charged their work, not the wall extent
// from the first one's start to the last one's end — the GPU can idle between
// them, and a render encoder's vertex and fragment stages are scheduled apart.
TEST_F(MetalTimestampSpans, MultiEncoderSpanExcludesTheGapsBetweenEncoders)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    IQueryPool* pool = device->GetQueryPool();
    if (pool == nullptr || !pool->IsValid())
    {
        GTEST_SKIP() << "device has no timestamp query pool";
    }

    constexpr size_t kSize = 4096;
    BufferDesc bd{};
    bd.size = kSize;
    bd.usage = static_cast<uint32_t>(BufferUsage::TransferSrc | BufferUsage::TransferDst);
    BufferHandle src = device->CreateBuffer(bd);
    BufferHandle dst = device->CreateBuffer(bd);
    ASSERT_TRUE(src.IsValid());
    ASSERT_TRUE(dst.IsValid());
    TextureDesc td{};
    td.width = 256;
    td.height = 256;
    td.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    td.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource);
    TextureHandle rt = device->CreateTexture(td);
    ASSERT_TRUE(rt.IsValid());

    const uint32_t slot = device->GetFrameIndex();
    pool->BeginFrame(slot);

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    // A span with work FIRST, so the span under test is not the command list's
    // first: a begin that binds to the previous encoder's end (the defect this
    // pins) is only distinguishable once an encoder has already closed.
    const uint32_t leadBegin = pool->WriteTimestamp(cl.get(), TimestampPoint::SpanBegin);
    cl->CopyBuffer(src, dst, kSize);
    const uint32_t leadEnd = pool->WriteTimestamp(cl.get(), TimestampPoint::SpanEnd);
    // One span, three encoders: blit, render, blit.
    const uint32_t spanBegin = pool->WriteTimestamp(cl.get(), TimestampPoint::SpanBegin);
    cl->CopyBuffer(src, dst, kSize);
    RenderPassDesc pass{};
    pass.colorTargets[0] = rt;
    pass.colorTargetCount = 1;
    pass.clearColor[0] = true;
    pass.depthTarget = INVALID_TEXTURE_HANDLE;
    pass.clearDepth = false;
    cl->BeginRenderPass(pass);
    cl->EndRenderPass();
    cl->CopyBuffer(src, dst, kSize);
    const uint32_t spanEnd = pool->WriteTimestamp(cl.get(), TimestampPoint::SpanEnd);
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->WaitForIdle();
    pool->BeginFrame(slot);

    QueryResult b{}, e{};
    ASSERT_TRUE(pool->GetTimestampResult(spanBegin, b) && b.Available);
    ASSERT_TRUE(pool->GetTimestampResult(spanEnd, e) && e.Available);

    uint64_t workTicks = 0;
    ASSERT_TRUE(pool->GetTimestampSpanTicks(spanBegin, spanEnd, workTicks))
        << "encoder-span backends must account per work unit";
    // NOT compared against the begin..end extent: the GPU may run the encoders
    // of one command buffer out of submission order (observed on M4 Max), so
    // the last encoder's end boundary can precede the first one's start and the
    // extent is neither an upper nor a lower bound on their summed work.
    EXPECT_GT(workTicks, 0u) << "three encoders of real work cannot sum to nothing";
    // The span really did cover more than one encoder.
    EXPECT_NE(pool->GetTimestampUnitId(spanBegin), pool->GetTimestampUnitId(spanEnd));

    // The span starts at the FIRST encoder created inside it — the one after
    // the lead span's — and not at the lead encoder it followed, whose work it
    // must not absorb.
    const uint32_t leadUnit = pool->GetTimestampUnitId(leadEnd);
    ASSERT_NE(leadUnit, IQueryPool::kInvalidTimestampUnit);
    EXPECT_EQ(pool->GetTimestampUnitId(spanBegin), leadUnit + 1)
        << "a span's begin must name its own first encoder, not the previous span's last";
    uint64_t leadTicks = 0;
    ASSERT_TRUE(pool->GetTimestampSpanTicks(leadBegin, leadEnd, leadTicks));
    uint64_t bothTicks = 0;
    ASSERT_TRUE(pool->GetTimestampSpanTicks(leadBegin, spanEnd, bothTicks));
    EXPECT_EQ(bothTicks, leadTicks + workTicks)
        << "the two spans' work must partition, with no encoder counted in both";

    device->DestroyTexture(rt);
    device->DestroyBuffer(src);
    device->DestroyBuffer(dst);
    device->Shutdown();
}

// A span that records no GPU work at all has no encoder to name; it must report
// zero, not the interval up to whatever encoder happens to come next.
TEST_F(MetalTimestampSpans, SpanWithoutGpuWorkReportsZero)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    IQueryPool* pool = device->GetQueryPool();
    if (pool == nullptr || !pool->IsValid())
    {
        GTEST_SKIP() << "device has no timestamp query pool";
    }

    constexpr size_t kSize = 256;
    BufferDesc bd{};
    bd.size = kSize;
    bd.usage = static_cast<uint32_t>(BufferUsage::TransferSrc | BufferUsage::TransferDst);
    BufferHandle src = device->CreateBuffer(bd);
    BufferHandle dst = device->CreateBuffer(bd);
    ASSERT_TRUE(src.IsValid());
    ASSERT_TRUE(dst.IsValid());

    const uint32_t slot = device->GetFrameIndex();
    pool->BeginFrame(slot);

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    // A first span with real work, so an encoder exists to attribute against.
    const uint32_t workBegin = pool->WriteTimestamp(cl.get(), TimestampPoint::SpanBegin);
    cl->CopyBuffer(src, dst, kSize);
    const uint32_t workEnd = pool->WriteTimestamp(cl.get(), TimestampPoint::SpanEnd);
    // An empty span: markers record no GPU work of their own.
    const uint32_t emptyBegin = pool->WriteTimestamp(cl.get(), TimestampPoint::SpanBegin);
    cl->SetMarker("EmptyPass");
    const uint32_t emptyEnd = pool->WriteTimestamp(cl.get(), TimestampPoint::SpanEnd);
    // A second span with work, which the empty span must NOT reach into.
    const uint32_t tailBegin = pool->WriteTimestamp(cl.get(), TimestampPoint::SpanBegin);
    cl->CopyBuffer(src, dst, kSize);
    const uint32_t tailEnd = pool->WriteTimestamp(cl.get(), TimestampPoint::SpanEnd);
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->WaitForIdle();
    pool->BeginFrame(slot);

    QueryResult wb{}, we{}, eb{}, ee{}, tb{}, te{};
    ASSERT_TRUE(pool->GetTimestampResult(workBegin, wb) && wb.Available);
    ASSERT_TRUE(pool->GetTimestampResult(workEnd, we) && we.Available);
    ASSERT_TRUE(pool->GetTimestampResult(emptyBegin, eb) && eb.Available);
    ASSERT_TRUE(pool->GetTimestampResult(emptyEnd, ee) && ee.Available);
    ASSERT_TRUE(pool->GetTimestampResult(tailBegin, tb) && tb.Available);
    ASSERT_TRUE(pool->GetTimestampResult(tailEnd, te) && te.Available);

    EXPECT_EQ(ee.Value, eb.Value) << "a span with no encoder of its own must measure zero";
    uint64_t emptyTicks = 1;
    ASSERT_TRUE(pool->GetTimestampSpanTicks(emptyBegin, emptyEnd, emptyTicks));
    EXPECT_EQ(emptyTicks, 0u);
    EXPECT_GE(te.Value, tb.Value);
    // All three spans sit in one blit encoder (a marker opens none), so the two
    // that recorded a copy must both report that encoder — equally. A begin
    // left bound to the previous span's END boundary instead would collapse the
    // tail span to zero while the lead span kept the encoder's full span.
    const uint32_t tailBeginUnit = pool->GetTimestampUnitId(tailBegin);
    ASSERT_NE(tailBeginUnit, IQueryPool::kInvalidTimestampUnit);
    EXPECT_EQ(tailBeginUnit, pool->GetTimestampUnitId(tailEnd))
        << "the span following a zero-work span must not straddle encoders";
    uint64_t leadTicks = 0;
    uint64_t tailTicks = 0;
    ASSERT_TRUE(pool->GetTimestampSpanTicks(workBegin, workEnd, leadTicks));
    ASSERT_TRUE(pool->GetTimestampSpanTicks(tailBegin, tailEnd, tailTicks));
    EXPECT_EQ(tailTicks, leadTicks)
        << "both spans recorded into the same encoder and must read it identically";
    EXPECT_GT(tailTicks, 0u) << "a span that recorded a copy into an open encoder reads that encoder, not zero";

    device->DestroyBuffer(src);
    device->DestroyBuffer(dst);
    device->Shutdown();
}

// The render graph folds a span shared by several passes into one measurement.
// Metal is the backend that produces such spans (Vulkan's per-command
// timestamps never share), so the fold has to be exercised here: two passes
// whose work lands in one blit encoder must report one distinct measurement,
// not two.
TEST_F(MetalTimestampSpans, RenderGraphFoldsOneEncoderSharedByTwoPassesIntoOneMeasurement)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    if (static_cast<MetalDevice&>(*device).UsesMetal4())
    {
        device->Shutdown();
        GTEST_SKIP() << "Copies run on named compute encoders per pass on Metal 4; GE_METAL_DISABLE_METAL4=1 tests shared blit spans";
    }
    IQueryPool* pool = device->GetQueryPool();
    if (pool == nullptr || !pool->IsValid())
    {
        GTEST_SKIP() << "device has no timestamp query pool";
    }

    constexpr size_t kSize = 4096;
    BufferDesc bd{};
    bd.size = kSize;
    bd.usage = static_cast<uint32_t>(BufferUsage::TransferSrc | BufferUsage::TransferDst);
    BufferHandle src = device->CreateBuffer(bd);
    BufferHandle dst = device->CreateBuffer(bd);
    ASSERT_TRUE(src.IsValid());
    ASSERT_TRUE(dst.IsValid());

    BufferDesc storage{};
    storage.size = 256;
    storage.usage = static_cast<uint32_t>(BufferUsage::Storage);

    RenderGraph::RGResourcePool persistent(device.get());
    RenderGraph::RGTransientPool transient(device.get());
    RenderGraph::RGUploadRing ring(device.get(), 2, 4096);
    RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);
    frame.SetProfilingEnabled(true);

    // Two frames: per-pass results resolve one slot-collection later.
    for (uint64_t n = 0; n < 2; ++n)
    {
        frame.BeginFrame(n);
        // Independent writes, so the graph orders nothing between the passes and
        // both copies land in one blit encoder (Metal barriers are no-ops, and a
        // first-touch barrier is hoisted to the submission front regardless).
        RenderGraph::RGBuffer a = frame.CreateBuffer("A", storage);
        RenderGraph::RGBuffer b = frame.CreateBuffer("B", storage);
        frame.AddPass("CopyA", 0, [&](RenderGraph::RGPassBuilder& p) { p.Write(a); },
                      [=](RenderGraph::RGContext& ctx) { ctx.Cmd->CopyBuffer(src, dst, kSize); });
        frame.AddPass("CopyB", 0, [&](RenderGraph::RGPassBuilder& p) { p.Write(b); },
                      [=](RenderGraph::RGContext& ctx) { ctx.Cmd->CopyBuffer(src, dst, kSize); });
        frame.MarkOutput(a);
        frame.MarkOutput(b);
        frame.Execute();
        device->WaitForIdle();
        pool->BeginFrame(device->GetFrameIndex());
    }

    const auto timings = frame.LastFrameProfiling().Passes;
    const auto stats = frame.LastResolveStats();
    ASSERT_EQ(frame.TimingSemantics(), TimestampSemantics::EncoderSpan);
    ASSERT_EQ(timings.size(), 2u);
    ASSERT_EQ(stats.ResolvedPasses, 2u);
    ASSERT_EQ(stats.NonMonotonic, 0u);

    // One encoder carried both passes, so both read the same span...
    EXPECT_EQ(timings[0].BeginUnit, timings[1].BeginUnit);
    EXPECT_EQ(timings[0].EndUnit, timings[1].EndUnit);
    EXPECT_DOUBLE_EQ(timings[0].GpuSpanMs, timings[1].GpuSpanMs);
    // The pass that joined the encoder the other pass opened reads that
    // encoder's span, not 0 ms.
    EXPECT_GT(timings[1].GpuSpanMs, 0.0);
    EXPECT_TRUE(timings[0].SpanShared);
    EXPECT_TRUE(timings[1].SpanShared);
    // ... and the frame total counts it once, through exactly one pass.
    EXPECT_EQ(stats.SharedSpanPasses, 1u);
    EXPECT_NE(timings[0].SpanCounted, timings[1].SpanCounted);
    EXPECT_DOUBLE_EQ(stats.DistinctSpanGpuMs, timings[0].GpuSpanMs);

    device->DestroyBuffer(src);
    device->DestroyBuffer(dst);
    device->Shutdown();
}

namespace
{
// Wraps setLabel: and popDebugGroup of the compute encoder class while it lives. Records each name (a label that is
// not empty) that a compute encoder gets, and counts the debug groups that are popped on a compute encoder.
class ComputeEncoderRecorder
{
  public:
    explicit ComputeEncoderRecorder(MTL::Device* device, bool metal4 = false)
    {
        NS::AutoreleasePool* pool = NS::AutoreleasePool::alloc()->init();
        Class encoderClass = nullptr;
        if (metal4)
        {
            MTL4::CommandAllocator* allocator = device->newCommandAllocator();
            MTL4::CommandBuffer* cmdBuf = device->newCommandBuffer();
            cmdBuf->beginCommandBuffer(allocator);
            MTL4::ComputeCommandEncoder* encoder = cmdBuf->computeCommandEncoder();
            encoderClass = object_getClass(reinterpret_cast<id>(encoder));
            encoder->endEncoding();
            cmdBuf->endCommandBuffer();
            cmdBuf->release();
            allocator->release();
        }
        else
        {
            MTL::CommandQueue* queue = device->newCommandQueue();
            MTL::ComputeCommandEncoder* encoder = queue->commandBuffer()->computeCommandEncoder();
            encoderClass = object_getClass(reinterpret_cast<id>(encoder));
            encoder->endEncoding();
            queue->release();
        }
        m_LabelMethod = class_getInstanceMethod(encoderClass, sel_registerName("setLabel:"));
        m_PopMethod = class_getInstanceMethod(encoderClass, sel_registerName("popDebugGroup"));
        pool->release();
        if (m_LabelMethod != nullptr && m_PopMethod != nullptr)
        {
            s_Active = this;
            m_OriginalLabel = method_setImplementation(m_LabelMethod, reinterpret_cast<IMP>(&RecordLabel));
            m_OriginalPop = method_setImplementation(m_PopMethod, reinterpret_cast<IMP>(&RecordPop));
        }
    }

    ~ComputeEncoderRecorder()
    {
        if (IsArmed())
        {
            method_setImplementation(m_LabelMethod, m_OriginalLabel);
            method_setImplementation(m_PopMethod, m_OriginalPop);
            s_Active = nullptr;
        }
    }

    ComputeEncoderRecorder(const ComputeEncoderRecorder&) = delete;
    ComputeEncoderRecorder& operator=(const ComputeEncoderRecorder&) = delete;

    bool IsArmed() const { return s_Active == this; }
    const std::vector<std::string>& Labels() const { return m_Labels; }
    uint32_t Pops() const { return m_Pops; }
    void Clear()
    {
        m_Labels.clear();
        m_Pops = 0;
    }

  private:
    // A method can belong to a base class that other encoder kinds share, so only a receiver that dispatches counts.
    static bool IsComputeEncoder(id self)
    {
        return class_respondsToSelector(object_getClass(self),
                                        sel_registerName("dispatchThreadgroups:threadsPerThreadgroup:"));
    }

    // The engine never sets an empty label. The Apple GPU driver can set an empty label when it reinitializes an
    // encoder object for a new encoder: that is no name, so it does not count.
    static void RecordLabel(id self, SEL selector, NS::String* label)
    {
        if (label != nullptr && label->length() > 0 && IsComputeEncoder(self))
        {
            const std::string_view text(label->utf8String());
            if (!text.starts_with("DriverCmdBufLevel"))
                s_Active->m_Labels.emplace_back(text);
        }
        reinterpret_cast<void (*)(id, SEL, NS::String*)>(s_Active->m_OriginalLabel)(self, selector, label);
    }

    static void RecordPop(id self, SEL selector)
    {
        if (IsComputeEncoder(self))
        {
            ++s_Active->m_Pops;
        }
        reinterpret_cast<void (*)(id, SEL)>(s_Active->m_OriginalPop)(self, selector);
    }

    static inline ComputeEncoderRecorder* s_Active = nullptr;
    Method m_LabelMethod = nullptr;
    Method m_PopMethod = nullptr;
    IMP m_OriginalLabel = nullptr;
    IMP m_OriginalPop = nullptr;
    std::vector<std::string> m_Labels;
    uint32_t m_Pops = 0;
};
} // namespace

// Each render-graph pass that dispatches gets its own compute encoder, named after the pass. Then a GPU trace row and
// the pass's own timing read that pass alone, as on Vulkan. Two compute passes in a row must not share one encoder.
TEST_F(MetalTimestampSpans, EachComputePassRecordsIntoItsOwnNamedEncoder)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    IQueryPool* pool = device->GetQueryPool();
    if (pool == nullptr || !pool->IsValid())
    {
        GTEST_SKIP() << "device has no timestamp query pool";
    }

    const DescriptorSetLayoutDesc layout = MakeUniformStorageLayout();
    PipelineHandle pipeline = CreateUniformStoragePipeline(*device, layout);
    ASSERT_TRUE(pipeline.IsValid());
    BufferHandle uniform = CreateBindingBuffer(*device, static_cast<uint32_t>(BufferUsage::Uniform));
    BufferHandle storage = CreateBindingBuffer(*device, static_cast<uint32_t>(BufferUsage::Storage));
    ASSERT_TRUE(uniform.IsValid() && storage.IsValid());
    DescriptorSetHandle set = CreateUniformStorageSet(*device, layout, uniform, storage);
    ASSERT_TRUE(set.IsValid());

    auto& metalDevice = static_cast<MetalDevice&>(*device);
    ComputeEncoderRecorder recorder(metalDevice.GetMTLDevice(), metalDevice.UsesMetal4());
    ASSERT_TRUE(recorder.IsArmed());

    BufferDesc written{};
    written.size = 256;
    written.usage = static_cast<uint32_t>(BufferUsage::Storage);

    RenderGraph::RGResourcePool persistent(device.get());
    RenderGraph::RGTransientPool transient(device.get());
    RenderGraph::RGUploadRing ring(device.get(), 2, 4096);
    RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);
    frame.SetProfilingEnabled(true);

    // Two frames: per-pass results resolve one slot-collection later. The labels and pops are the last frame's.
    for (uint64_t n = 0; n < 2; ++n)
    {
        recorder.Clear();
        frame.BeginFrame(n);
        RenderGraph::RGBuffer a = frame.CreateBuffer("A", written);
        RenderGraph::RGBuffer b = frame.CreateBuffer("B", written);
        const auto dispatch = [=](RenderGraph::RGContext& ctx) {
            ctx.Cmd->SetPipeline(pipeline);
            ctx.Cmd->BindDescriptorSet(0, set, pipeline);
            ctx.Cmd->Dispatch(1, 1, 1);
        };
        frame.AddPass("DispatchA", 0, [&](RenderGraph::RGPassBuilder& p) { p.Write(a); }, dispatch);
        frame.AddPass("DispatchB", 0, [&](RenderGraph::RGPassBuilder& p) { p.Write(b); }, dispatch);
        frame.MarkOutput(a);
        frame.MarkOutput(b);
        frame.Execute();
        device->WaitForIdle();
        pool->BeginFrame(device->GetFrameIndex());
    }

    std::vector<std::string> names = recorder.Labels();
    std::sort(names.begin(), names.end());
    EXPECT_EQ(names, (std::vector<std::string>{"DispatchA", "DispatchB"}));
    // A pass pushes its debug group before it opens its compute encoder, so the group must not be popped on that
    // encoder: the pass ends the encoder first and pops the group where it pushed it.
    EXPECT_EQ(recorder.Pops(), 0u);

    const auto timings = frame.LastFrameProfiling().Passes;
    ASSERT_EQ(timings.size(), 2u);
    EXPECT_NE(timings[0].BeginUnit, timings[1].BeginUnit);
    EXPECT_FALSE(timings[0].SpanShared);
    EXPECT_FALSE(timings[1].SpanShared);

    device->DestroyDescriptorSet(set);
    device->DestroyBuffer(uniform);
    device->DestroyBuffer(storage);
    device->Shutdown();
}

// A pass that begins while a compute encoder from outside any event is open gets its own encoder, named after the
// pass. The open encoder has no name, so a pass that joined it would get no row of its own.
TEST_F(MetalTimestampSpans, PassAfterADispatchOutsideAnyEventGetsItsOwnNamedEncoder)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    const DescriptorSetLayoutDesc layout = MakeUniformStorageLayout();
    PipelineHandle pipeline = CreateUniformStoragePipeline(*device, layout);
    ASSERT_TRUE(pipeline.IsValid());
    BufferHandle uniform = CreateBindingBuffer(*device, static_cast<uint32_t>(BufferUsage::Uniform));
    BufferHandle storage = CreateBindingBuffer(*device, static_cast<uint32_t>(BufferUsage::Storage));
    ASSERT_TRUE(uniform.IsValid() && storage.IsValid());
    DescriptorSetHandle set = CreateUniformStorageSet(*device, layout, uniform, storage);
    ASSERT_TRUE(set.IsValid());

    auto& metalDevice = static_cast<MetalDevice&>(*device);
    ComputeEncoderRecorder recorder(metalDevice.GetMTLDevice(), metalDevice.UsesMetal4());
    ASSERT_TRUE(recorder.IsArmed());

    // A new encoder starts with no binds, so the pass sets its pipeline and set again, as a render-graph pass does.
    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    cl->SetPipeline(pipeline);
    cl->BindDescriptorSet(0, set, pipeline);
    cl->Dispatch(1, 1, 1);
    cl->BeginEvent("X");
    cl->SetPipeline(pipeline);
    cl->BindDescriptorSet(0, set, pipeline);
    cl->Dispatch(1, 1, 1);
    cl->EndEvent();
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->WaitForIdle();

    EXPECT_EQ(recorder.Labels(), (std::vector<std::string>{"X"}));

    device->DestroyDescriptorSet(set);
    device->DestroyBuffer(uniform);
    device->DestroyBuffer(storage);
    device->Shutdown();
}

// ClearColorImageSubresource is a transfer clear: the engine contract (and
// vkCmdClearColorImage) needs only TransferDst usage. Metal's render-pass
// clear needs MTLTextureUsageRenderTarget, which a texture created
// ShaderResource | TransferDst does not carry, so those textures clear by a
// blit. The MetalDebugLayer ctest entry runs these with MTL_DEBUG_LAYER=1,
// where a render-pass clear of such a texture aborts the process.
namespace
{

TextureHandle CreateClearTexture(IDevice& device, TextureFormat format, uint32_t width, uint32_t height,
                                 bool renderTarget, const char* name, uint32_t mips = 1, uint32_t layers = 1,
                                 uint32_t depth = 1)
{
    TextureDesc desc{};
    desc.width = width;
    desc.height = height;
    desc.depth = depth;
    desc.mipLevels = mips;
    desc.arrayLayers = layers;
    desc.format = static_cast<uint32_t>(format);
    TextureUsage usage = TextureUsage::ShaderResource | TextureUsage::TransferSrc | TextureUsage::TransferDst;
    if (renderTarget)
    {
        usage = usage | TextureUsage::RenderTarget;
    }
    desc.usage = static_cast<uint32_t>(usage);
    desc.debugName = name;
    return device.CreateTexture(desc);
}

// The tightly packed bytes of one subresource (every slice of a volume).
std::vector<uint8_t> ReadBackSubresource(IDevice& device, TextureHandle texture, uint32_t mip, uint32_t layer,
                                         uint32_t width, uint32_t height, uint32_t texelBytes, uint32_t depth = 1)
{
    const size_t bytes = static_cast<size_t>(width) * height * depth * texelBytes;
    const BufferHandle readback = device.CreateReadbackBuffer(bytes, "ClearReadback");
    auto cl = device.CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    cl->CopyTextureSubresourceToBuffer(texture, mip, layer, readback, width, height, 0, 0, 0, 0, depth, 0);
    cl->End();
    device.ExecuteCommandLists({cl.get()});
    device.WaitForIdle();
    std::vector<uint8_t> out(bytes);
    const auto* mapped = static_cast<const uint8_t*>(device.MapBuffer(readback));
    if (mapped != nullptr)
    {
        std::memcpy(out.data(), mapped, bytes);
        device.UnmapBuffer(readback);
    }
    device.DestroyBuffer(readback);
    return out;
}

void ClearSubresource(IDevice& device, TextureHandle texture, uint32_t mip, uint32_t layer, const GameEngine::ColorLinear& color)
{
    auto cl = device.CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    cl->ClearColorImageSubresource(texture, mip, layer, color);
    cl->End();
    device.ExecuteCommandLists({cl.get()});
    device.WaitForIdle();
}

size_t CountFloatsNotEqualTo(const std::vector<uint8_t>& bytes, float expected)
{
    size_t mismatches = 0;
    for (size_t offset = 0; offset + sizeof(float) <= bytes.size(); offset += sizeof(float))
    {
        float value = 0.0f;
        std::memcpy(&value, bytes.data() + offset, sizeof(value));
        mismatches += value != expected ? 1u : 0u;
    }
    return mismatches;
}

} // namespace

// Every texel of exactly the named subresource: a mip and layer of an array
// texture large enough to take more than one staging band, and every slice of
// a volume (a volume's layer-0 subresource is its whole mip, as in Vulkan).
TEST(MetalClear, ClearsATextureWithoutRenderTargetUsage)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    // 1024 x 300 R32_FLOAT is 1.2 MiB per layer: two bands of rows.
    constexpr uint32_t kWidth = 1024;
    constexpr uint32_t kHeight = 300;
    const TextureHandle array = CreateClearTexture(*device, TextureFormat::R32_FLOAT, kWidth, kHeight,
                                                   /*renderTarget=*/false, "ClearArray", /*mips=*/2, /*layers=*/2);
    ASSERT_TRUE(array.IsValid());
    const GameEngine::ColorLinear layer0(0.75f, 0.0f, 0.0f, 0.0f);
    const GameEngine::ColorLinear layer1(0.25f, 0.0f, 0.0f, 0.0f);
    const GameEngine::ColorLinear layer1Mip1(-2.0f, 0.0f, 0.0f, 0.0f);
    ClearSubresource(*device, array, 0, 0, layer0);
    ClearSubresource(*device, array, 0, 1, layer1);
    ClearSubresource(*device, array, 1, 1, layer1Mip1);
    EXPECT_EQ(CountFloatsNotEqualTo(ReadBackSubresource(*device, array, 0, 0, kWidth, kHeight, 4), 0.75f), 0u);
    EXPECT_EQ(CountFloatsNotEqualTo(ReadBackSubresource(*device, array, 0, 1, kWidth, kHeight, 4), 0.25f), 0u);
    EXPECT_EQ(CountFloatsNotEqualTo(ReadBackSubresource(*device, array, 1, 1, kWidth / 2, kHeight / 2, 4), -2.0f),
              0u);

    constexpr uint32_t kVolumeDim = 4;
    constexpr uint32_t kSlices = 3;
    const TextureHandle volume = CreateClearTexture(*device, TextureFormat::R32_FLOAT, kVolumeDim, kVolumeDim,
                                                    /*renderTarget=*/false, "ClearVolume", 1, 1, kSlices);
    ASSERT_TRUE(volume.IsValid());
    const GameEngine::ColorLinear half(0.5f, 0.0f, 0.0f, 0.0f);
    ClearSubresource(*device, volume, 0, 0, half);
    EXPECT_EQ(CountFloatsNotEqualTo(
                  ReadBackSubresource(*device, volume, 0, 0, kVolumeDim, kVolumeDim, 4, kSlices), 0.5f),
              0u);

    device->DestroyTexture(volume);
    device->DestroyTexture(array);
    device->Shutdown();
}

// The blit stores the bytes a render-pass clear to the same color stores, in
// every color format either path can clear: two textures per format, one with
// render-target usage (render-pass clear) and one without (blit), are cleared
// alike and read back. UNORM and sRGB channels may differ by one step (the
// GPU's own rounding); the rest match exactly.
TEST(MetalClear, TransferClearStoresWhatARenderPassClearStores)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    enum class Compare
    {
        Exact,
        UnormStep8,
        Packed1010102,
        Packed111110,
    };
    struct Case
    {
        TextureFormat Format;
        GameEngine::ColorLinear Color;
        Compare Mode;
    };
    const Case kCases[] = {
        {TextureFormat::RGBA8_UNORM, {0.2f, 0.4f, 0.6f, 0.8f}, Compare::UnormStep8},
        {TextureFormat::BGRA8_UNORM, {0.2f, 0.4f, 0.6f, 0.8f}, Compare::UnormStep8},
        {TextureFormat::RGBA8_SRGB, {0.2f, 0.4f, 0.6f, 0.8f}, Compare::UnormStep8},
        {TextureFormat::BGRA8_SRGB, {0.05f, 0.4f, 0.9f, 0.3f}, Compare::UnormStep8},
        {TextureFormat::R8_UNORM, {0.3f, 0.0f, 0.0f, 0.0f}, Compare::UnormStep8},
        {TextureFormat::R8G8_UNORM, {1.5f, -0.5f, 0.0f, 0.0f}, Compare::UnormStep8},
        {TextureFormat::R8_UINT, {7.0f, 0.0f, 0.0f, 0.0f}, Compare::Exact},
        {TextureFormat::RGBA8_SINT, {-3.0f, 5.0f, -100.0f, 100.0f}, Compare::Exact},
        {TextureFormat::R16G16_UINT, {300.0f, 65535.0f, 0.0f, 0.0f}, Compare::Exact},
        {TextureFormat::RGBA16_SINT, {-2.0f, 2.0f, -30000.0f, 30000.0f}, Compare::Exact},
        {TextureFormat::R32_UINT, {123456.0f, 0.0f, 0.0f, 0.0f}, Compare::Exact},
        {TextureFormat::RGBA32_SINT, {-7.0f, 8.0f, -9.0f, 10.0f}, Compare::Exact},
        {TextureFormat::R16_FLOAT, {0.1f, 0.0f, 0.0f, 0.0f}, Compare::Exact},
        {TextureFormat::R16G16_FLOAT, {-1.25f, 1000.0f, 0.0f, 0.0f}, Compare::Exact},
        {TextureFormat::R16G16B16A16_FLOAT, {0.1f, 0.2f, 0.3f, 1.0f}, Compare::Exact},
        {TextureFormat::R16G16B16A16_UNORM, {0.2f, 0.4f, 0.6f, 1.0f}, Compare::Exact},
        {TextureFormat::R16_UNORM, {0.7f, 0.0f, 0.0f, 0.0f}, Compare::Exact},
        {TextureFormat::R32_FLOAT, {0.1f, 0.0f, 0.0f, 0.0f}, Compare::Exact},
        {TextureFormat::R32G32_FLOAT, {-3.5f, 1e6f, 0.0f, 0.0f}, Compare::Exact},
        {TextureFormat::R32G32B32A32_FLOAT, {0.1f, -0.2f, 0.3f, 4.0f}, Compare::Exact},
        {TextureFormat::RGB10A2_UNORM, {0.2f, 0.4f, 0.6f, 0.7f}, Compare::Packed1010102},
        {TextureFormat::R11G11B10_FLOAT, {0.1f, 2.5f, 0.3f, 0.0f}, Compare::Packed111110},
    };

    constexpr uint32_t kDim = 4;
    for (const Case& c : kCases)
    {
        const uint32_t texelBytes = BytesPerPixel(c.Format);
        SCOPED_TRACE(::testing::Message() << "format " << static_cast<uint32_t>(c.Format));
        const TextureHandle viaRenderPass =
            CreateClearTexture(*device, c.Format, kDim, kDim, /*renderTarget=*/true, "ClearByRenderPass");
        const TextureHandle viaBlit =
            CreateClearTexture(*device, c.Format, kDim, kDim, /*renderTarget=*/false, "ClearByBlit");
        ASSERT_TRUE(viaRenderPass.IsValid());
        ASSERT_TRUE(viaBlit.IsValid());
        ClearSubresource(*device, viaRenderPass, 0, 0, c.Color);
        ClearSubresource(*device, viaBlit, 0, 0, c.Color);
        const std::vector<uint8_t> expected = ReadBackSubresource(*device, viaRenderPass, 0, 0, kDim, kDim, texelBytes);
        const std::vector<uint8_t> actual = ReadBackSubresource(*device, viaBlit, 0, 0, kDim, kDim, texelBytes);
        ASSERT_EQ(expected.size(), actual.size());

        for (size_t texel = 0; texel < expected.size() / texelBytes; ++texel)
        {
            const uint8_t* e = expected.data() + texel * texelBytes;
            const uint8_t* a = actual.data() + texel * texelBytes;
            if (c.Mode == Compare::UnormStep8)
            {
                for (uint32_t i = 0; i < texelBytes; ++i)
                {
                    EXPECT_LE(std::abs(int(e[i]) - int(a[i])), 1) << "texel " << texel << " byte " << i;
                }
                continue;
            }
            if (c.Mode == Compare::Exact)
            {
                EXPECT_EQ(std::memcmp(e, a, texelBytes), 0) << "texel " << texel;
                continue;
            }
            uint32_t ev = 0;
            uint32_t av = 0;
            std::memcpy(&ev, e, 4);
            std::memcpy(&av, a, 4);
            const std::array<std::pair<uint32_t, uint32_t>, 4> fields =
                c.Mode == Compare::Packed1010102
                    ? std::array<std::pair<uint32_t, uint32_t>, 4>{{{0, 10}, {10, 10}, {20, 10}, {30, 2}}}
                    : std::array<std::pair<uint32_t, uint32_t>, 4>{{{0, 11}, {11, 11}, {22, 10}, {0, 0}}};
            for (const auto& [shift, bits] : fields)
            {
                if (bits == 0)
                {
                    continue;
                }
                const int mask = (1 << bits) - 1;
                EXPECT_LE(std::abs(int((ev >> shift) & mask) - int((av >> shift) & mask)), 1)
                    << "texel " << texel << " field at bit " << shift;
            }
        }
        device->DestroyTexture(viaBlit);
        device->DestroyTexture(viaRenderPass);
    }
    device->Shutdown();
}

// The MetalDebugLayer ctest entry is only evidence while the layer is really
// loaded: Metal wraps the device in its debug class exactly when
// MTL_DEBUG_LAYER is set before the device is created.
TEST(MetalDebugLayer, WrapsTheDeviceExactlyWhenRequested)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    const bool layerRequested = GameEngine::Platform::EnvironmentSwitchEnabled("MTL_DEBUG_LAYER", false);
    EXPECT_EQ(MetalDebugLayerLoaded(*device), layerRequested)
        << "device class " << object_getClassName(reinterpret_cast<id>(static_cast<MetalDevice&>(*device).GetMTLDevice()));
    device->Shutdown();
}

#if RENDERING_HAS_SHADERC

// A pass on a combined depth-stencil target also binds that target as its
// stencil attachment, so a pipeline drawn there must name the same stencil
// format. Under the MetalDebugLayer ctest entry, a mismatch aborts the bind.
TEST(MetalDebugLayer, APipelineDrawsIntoACombinedDepthStencilTarget)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }

    static const char* kVert = R"(
#version 450
void main()
{
    const vec2 positions[3] = vec2[3](
        vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    gl_Position = vec4(positions[gl_VertexIndex], 0.5, 1.0);
}
)";
    static const char* kFrag = R"(
#version 450
layout(location = 0) out vec4 outColor;
void main() { outColor = vec4(0.0, 1.0, 0.0, 1.0); }
)";
    const std::vector<uint8_t> vertSpv = CompileGlsl(kVert, shaderc_vertex_shader, "depth-stencil-pass.vert");
    const std::vector<uint8_t> fragSpv = CompileGlsl(kFrag, shaderc_fragment_shader, "depth-stencil-pass.frag");
    ASSERT_FALSE(vertSpv.empty());
    ASSERT_FALSE(fragSpv.empty());

    constexpr uint32_t kRtDim = 16;
    TextureDesc rtDesc{};
    rtDesc.width = kRtDim;
    rtDesc.height = kRtDim;
    rtDesc.format = static_cast<uint32_t>(TextureFormat::BGRA8_UNORM);
    rtDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::TransferSrc);
    const TextureHandle rt = device->CreateTexture(rtDesc);
    ASSERT_TRUE(rt.IsValid());
    TextureDesc depthDesc = rtDesc;
    depthDesc.format = static_cast<uint32_t>(TextureFormat::D32_SFLOAT_S8_UINT);
    depthDesc.usage = static_cast<uint32_t>(TextureUsage::DepthStencil);
    const TextureHandle depth = device->CreateTexture(depthDesc);
    ASSERT_TRUE(depth.IsValid());

    PipelineDesc pipelineDesc{};
    pipelineDesc.type = PipelineType::Graphics;
    pipelineDesc.vertexShader = vertSpv;
    pipelineDesc.pixelShader = fragSpv;
    pipelineDesc.colorAttachmentFormats = {static_cast<uint32_t>(TextureFormat::BGRA8_UNORM)};
    pipelineDesc.depthAttachmentFormat = static_cast<uint32_t>(TextureFormat::D32_SFLOAT_S8_UINT);
    pipelineDesc.rasterizationState.cullMode = CullModeFlagBits::None;
    pipelineDesc.depthStencilState.depthTestEnable = true;
    pipelineDesc.depthStencilState.depthWriteEnable = true;
    pipelineDesc.debugName = "MetalCombinedDepthStencilTriangle";
    const PipelineHandle pipeline = device->CreatePipeline(pipelineDesc);
    ASSERT_TRUE(pipeline.IsValid());

    BufferDesc readbackDesc{};
    readbackDesc.size = static_cast<size_t>(kRtDim) * kRtDim * 4;
    readbackDesc.usage = static_cast<uint32_t>(BufferUsage::TransferDst);
    BufferHandle readback = device->CreateBuffer(readbackDesc);
    ASSERT_TRUE(readback.IsValid());

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    RenderPassDesc pass{};
    pass.colorTargets[0] = rt;
    pass.colorTargetCount = 1;
    pass.clearColor[0] = true;
    pass.clearColorValue[0].r = 1.0f;
    pass.clearColorValue[0].a = 1.0f;
    pass.depthTarget = depth;
    pass.clearDepth = true;
    pass.clearDepthValue = ReverseZ::kClearFar;
    pass.depthLoadOp = RenderPassDesc::LoadOp::Clear;
    pass.depthStoreOp = RenderPassDesc::StoreOp::Store;
    cl->BeginRenderPass(pass);
    cl->SetPipeline(pipeline);
    cl->SetViewport(0.0f, 0.0f, static_cast<float>(kRtDim), static_cast<float>(kRtDim));
    cl->SetScissor(0, 0, kRtDim, kRtDim);
    cl->Draw(3);
    cl->EndRenderPass();
    cl->Barrier(ResourceBarrier::CreateTextureBarrier(rt, ResourceState::RenderTarget, ResourceState::CopySource));
    cl->CopyTextureToBuffer(rt, readback, kRtDim, kRtDim);
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->WaitForIdle();

    const uint8_t* mapped = static_cast<const uint8_t*>(device->MapBuffer(readback));
    ASSERT_NE(mapped, nullptr);
    const uint8_t* center = mapped + ((kRtDim / 2) * kRtDim + kRtDim / 2) * 4;
    EXPECT_EQ(center[1], 255u) << "the triangle did not pass the depth test of the combined target";
    EXPECT_EQ(center[2], 0u) << "red clear remained";

    device->DestroyBuffer(readback);
    device->DestroyTexture(depth);
    device->DestroyTexture(rt);
    device->Shutdown();
}

#endif // RENDERING_HAS_SHADERC

#if RENDERING_HAS_SHADERC && RENDERING_ENABLE_SPIRV_REFLECTION

// PushBlockMslLayout::MslSize is what ShaderReflectionMetadata's whole-tree
// push-block check relies on; here Metal itself reports the size of the
// struct it binds for each block shape the trap covers.
TEST(MetalSpirvPipeline, MslPushStructIsTheBlockRoundedUpToItsLargestAlignment)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    struct Shape
    {
        const char* Members; // GLSL member declarations
        const char* Sum;     // an expression reading every member through `pc`
        uint32_t SpirvEnd;
        uint32_t MslSize;
    };
    const Shape kShapes[] = {
        {"ivec2 a; int b; int c; int d;", "float(pc.a.x + pc.b + pc.c + pc.d)", 20, 24},
        {"ivec2 a; int b; int c; int d; int pad;", "float(pc.a.x + pc.b + pc.c + pc.d + pc.pad)", 24, 24},
        {"vec4 a; vec2 b; float c; float d; float e; float f;", "pc.a.x + pc.b.x + pc.c + pc.d + pc.e + pc.f", 40, 48},
        {"mat4 a; mat4 b; uint c; uint d;", "pc.a[0].x + pc.b[0].x + float(pc.c + pc.d)", 136, 144},
        {"float a; vec3 b;", "pc.a + pc.b.x", 28, 32},
        {"float a; float b; vec2 c; uint d;", "pc.a + pc.b + pc.c.x + float(pc.d)", 20, 24},
        {"uint a; uint b; uint c;", "float(pc.a + pc.b + pc.c)", 12, 12},
    };

    DescriptorSetLayoutDesc layout{};
    DescriptorBinding storage{};
    storage.binding = 0;
    storage.type = DescriptorType::StorageBuffer;
    storage.shaderStages = kShaderStageCompute;
    layout.bindings.push_back(storage);
    const std::vector<const DescriptorSetLayoutDesc*> layouts{&layout};
    MTL::Device* mtl = static_cast<MetalDevice&>(*device).GetMTLDevice();

    for (const Shape& shape : kShapes)
    {
        SCOPED_TRACE(shape.Members);
        const std::string glsl = std::string("#version 450\nlayout(local_size_x = 1) in;\n"
                                             "layout(set = 0, binding = 0, std430) buffer Out { float v; } uOut;\n"
                                             "layout(push_constant) uniform Push { ") +
                                 shape.Members + " } pc;\nvoid main() { uOut.v = " + shape.Sum + "; }\n";
        const std::vector<uint8_t> spv = CompileGlsl(glsl.c_str(), shaderc_compute_shader, "push_shape.comp");
        ASSERT_FALSE(spv.empty()) << glsl;

        ReflectionOptions opts{};
        StageReflectionResult reflected{};
        std::string reflectError;
        ASSERT_TRUE(ReflectSpirv(ShaderStageKind::Compute, reinterpret_cast<const uint32_t*>(spv.data()),
                                 spv.size() / 4, opts, reflected, &reflectError))
            << reflectError;
        ASSERT_EQ(reflected.Pcr.size(), 1u);
        EXPECT_EQ(PushBlockMslLayout::SpirvEnd(reflected.Pcr[0].Block), shape.SpirvEnd);
        EXPECT_EQ(PushBlockMslLayout::MslSize(reflected.Pcr[0].Block), shape.MslSize);

        const MetalShaderTranslation translation = TranslateSpirvToMsl(spv, MetalShaderStage::Compute, layouts, nullptr);
        ASSERT_TRUE(translation.Success) << translation.Error;
        NS::Error* error = nullptr;
        MTL::Library* library =
            mtl->newLibrary(NS::String::string(translation.Msl.c_str(), NS::UTF8StringEncoding), nullptr, &error);
        ASSERT_NE(library, nullptr) << translation.Msl;
        MTL::Function* function =
            library->newFunction(NS::String::string(translation.EntryPoint.c_str(), NS::UTF8StringEncoding));
        ASSERT_NE(function, nullptr);
        MTL::ComputePipelineReflection* reflection = nullptr;
        MTL::ComputePipelineState* pipeline = mtl->newComputePipelineState(
            function, MTL::PipelineOptionBindingInfo | MTL::PipelineOptionBufferTypeInfo, &reflection, &error);
        ASSERT_NE(pipeline, nullptr);
        ASSERT_NE(reflection, nullptr);
        uint32_t metalBytes = 0;
        NS::Array* bindings = reflection->bindings();
        for (NS::UInteger i = 0; i < bindings->count(); ++i)
        {
            auto* binding = bindings->object<MTL::Binding>(i);
            if (binding->type() == MTL::BindingTypeBuffer && binding->index() == kMetalPushConstantBufferIndex)
                metalBytes = static_cast<uint32_t>(static_cast<MTL::BufferBinding*>(binding)->bufferDataSize());
        }
        EXPECT_EQ(metalBytes, shape.MslSize) << translation.Msl;
        pipeline->release();
        function->release();
        library->release();
    }
    device->Shutdown();
}


// The acceleration-structure backend builds a BLAS and a TLAS in one command list, and a ray query
// in a later dispatch of the same list hits the triangle: the build barriers order the TLAS after
// the BLAS and the dispatch after the TLAS, and every structure is resident.
TEST(MetalAccelerationStructures, RayQueryHitsTheTriangleOfABlasBuiltInTheSameList)
{
    using GameEngine::Mathematics::Vector2;
    using GameEngine::Mathematics::Vector3;
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    IAccelerationStructureBackend* backend = device->GetAccelerationStructureBackend();
    if (backend == nullptr)
    {
        GTEST_SKIP() << "the device has no acceleration-structure support";
    }

    // A triangle in the plane z = 5 that covers the ray along +Z from the origin.
    const std::array<Vector3, 3> vertices{Vector3{-1.0f, -1.0f, 5.0f}, Vector3{3.0f, -1.0f, 5.0f},
                                          Vector3{-1.0f, 3.0f, 5.0f}};
    const std::array<uint16_t, 3> indices{0, 1, 2};
    const uint32_t buildInput = static_cast<uint32_t>(BufferUsage::AccelerationStructureBuildInput |
                                                      BufferUsage::ShaderDeviceAddress | BufferUsage::Storage);
    const BufferHandle vertexBuffer = CreateBufferWithData(*device, buildInput, vertices.data(), sizeof(vertices));
    const BufferHandle indexBuffer = CreateBufferWithData(*device, buildInput, indices.data(), sizeof(indices));
    ASSERT_TRUE(vertexBuffer.IsValid());
    ASSERT_TRUE(indexBuffer.IsValid());

    BlasTriangleGeometry geometry{};
    geometry.VertexAddress = device->GetBufferDeviceAddress(vertexBuffer);
    geometry.VertexStrideBytes = sizeof(Vector3);
    geometry.MaxVertex = 2;
    geometry.IndexAddress = device->GetBufferDeviceAddress(indexBuffer);
    geometry.IndexCount = 3;
    geometry.IndexKind = IndexType::Uint16;
    const AccelerationStructureHandle blas = backend->CreateBlas(geometry);
    ASSERT_TRUE(blas.IsValid());
    ASSERT_TRUE(backend->ReserveBlasScratch(blas));
    const TlasSlotHandle tlas = backend->AcquireTlasSlot("RayQueryTest");
    ASSERT_TRUE(backend->PrepareTlas(tlas, 1));

    constexpr uint32_t kCustomIndex = 7;
    TlasInstanceData instance{};
    instance.Transform[0] = instance.Transform[5] = instance.Transform[10] = 1.0f;
    instance.CustomIndexAndMask = kCustomIndex | (0xFFu << 24);
    instance.BlasAddress = backend->GetBlasDeviceAddress(blas);
    BufferDesc instanceDesc{};
    instanceDesc.size = sizeof(instance);
    instanceDesc.usage = buildInput;
    instanceDesc.memoryUsage = BufferMemoryUsage::Upload;
    const BufferHandle instanceBuffer = device->CreateBuffer(instanceDesc);
    ASSERT_TRUE(instanceBuffer.IsValid());
    device->UpdateBuffer(instanceBuffer, 0, sizeof(instance), &instance);

    // Invocation 0 casts along +Z and hits; invocation 1 casts along -Z and misses.
    static const char* kComp = R"(
#version 460
#extension GL_EXT_ray_query : require
layout(local_size_x = 2) in;
layout(std430, set = 0, binding = 0) buffer Out { vec2 values[]; } uOut;
layout(set = 0, binding = 1) uniform accelerationStructureEXT uTlas;
void main()
{
    float direction = gl_LocalInvocationID.x == 0u ? 1.0 : -1.0;
    rayQueryEXT rq;
    rayQueryInitializeEXT(rq, uTlas, gl_RayFlagsOpaqueEXT, 0xFFu, vec3(0.0), 0.01, vec3(0.0, 0.0, direction), 100.0);
    while (rayQueryProceedEXT(rq)) { }
    bool hit = rayQueryGetIntersectionTypeEXT(rq, true) != gl_RayQueryCommittedIntersectionNoneEXT;
    uOut.values[gl_LocalInvocationID.x] =
        hit ? vec2(rayQueryGetIntersectionTEXT(rq, true), float(rayQueryGetIntersectionInstanceCustomIndexEXT(rq, true)))
            : vec2(-1.0);
}
)";
    const std::vector<uint8_t> spv = CompileGlsl(kComp, shaderc_compute_shader, "rayquery-hit.comp");
    ASSERT_FALSE(spv.empty());
    DescriptorSetLayoutDesc layout{};
    DescriptorBinding output{};
    output.binding = 0;
    output.type = DescriptorType::StorageBuffer;
    output.shaderStages = kShaderStageCompute;
    layout.bindings.push_back(output);
    DescriptorBinding structure{};
    structure.binding = 1;
    structure.type = DescriptorType::AccelerationStructure;
    structure.shaderStages = kShaderStageCompute;
    layout.bindings.push_back(structure);
    PipelineDesc pipelineDesc{};
    pipelineDesc.type = PipelineType::Compute;
    pipelineDesc.computeShader = spv;
    pipelineDesc.descriptorSetLayouts = {layout};
    pipelineDesc.debugName = "RayQueryHit";
    const PipelineHandle pipeline = device->CreatePipeline(pipelineDesc);
    ASSERT_TRUE(pipeline.IsValid());

    BufferDesc outputDesc{};
    outputDesc.size = 2 * sizeof(Vector2);
    outputDesc.usage = static_cast<uint32_t>(BufferUsage::Storage);
    outputDesc.memoryUsage = BufferMemoryUsage::Readback;
    const BufferHandle outputBuffer = device->CreateBuffer(outputDesc);
    ASSERT_TRUE(outputBuffer.IsValid());
    DescriptorSetDesc setDesc{};
    setDesc.layout = layout;
    const DescriptorSetHandle set = device->CreateDescriptorSet(setDesc);
    ASSERT_TRUE(set.IsValid());
    device->UpdateStorageBufferBinding(set, 0, outputBuffer, 0, outputDesc.size);

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    backend->RecordPreBuildBarrier(*cl);
    backend->RecordBlasBuild(*cl, blas, geometry);
    backend->RecordTlasBuild(*cl, tlas, instanceBuffer, 0, 1);
    // The set names the TLAS slot, which holds its structure once PrepareTlas ran.
    DescriptorSetUpdate update{};
    update.binding = 1;
    update.type = DescriptorType::AccelerationStructure;
    update.accelerationStructures = {tlas};
    device->UpdateDescriptorSet(set, update);
    cl->SetPipeline(pipeline);
    cl->BindDescriptorSet(0, set, pipeline);
    cl->Dispatch(1);
    cl->End();
    device->ExecuteCommandLists({cl.get()});
    device->WaitForIdle();

    const auto* values = static_cast<const Vector2*>(device->MapBuffer(outputBuffer));
    ASSERT_NE(values, nullptr);
    EXPECT_FLOAT_EQ(values[0].x, 5.0f) << "the ray along +Z must hit the triangle at z = 5";
    EXPECT_FLOAT_EQ(values[0].y, static_cast<float>(kCustomIndex));
    EXPECT_FLOAT_EQ(values[1].x, -1.0f) << "the ray along -Z must miss";

    device->DestroyDescriptorSet(set);
    device->DestroyPipeline(pipeline);
    backend->ReleaseTlasSlot(tlas);
    backend->DestroyBlas(blas);
    device->DestroyBuffer(outputBuffer);
    device->DestroyBuffer(instanceBuffer);
    device->DestroyBuffer(indexBuffer);
    device->DestroyBuffer(vertexBuffer);
    device->Shutdown();
}

TEST(MetalAccelerationStructures, CompactsLargeStaticBlasAcrossFramesAndShrinksMemory)
{
    using GameEngine::Mathematics::Vector3;
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    IAccelerationStructureBackend* backend = device->GetAccelerationStructureBackend();
    if (backend == nullptr)
    {
        GTEST_SKIP() << "the device has no acceleration-structure support";
    }

    // Build a 25x25 grid (24*24*2 = 1152 triangles >= 1024 compaction threshold).
    constexpr uint32_t kGrid = 25u;
    std::vector<Vector3> verts;
    verts.reserve(kGrid * kGrid);
    for (uint32_t z = 0; z < kGrid; ++z)
    {
        for (uint32_t x = 0; x < kGrid; ++x)
        {
            verts.push_back(Vector3{static_cast<float>(x) * 0.1f, static_cast<float>((x + z) & 1u) * 0.05f,
                                    static_cast<float>(z) * 0.1f});
        }
    }
    std::vector<uint32_t> indices;
    indices.reserve((kGrid - 1u) * (kGrid - 1u) * 6u);
    for (uint32_t z = 0; z + 1u < kGrid; ++z)
    {
        for (uint32_t x = 0; x + 1u < kGrid; ++x)
        {
            const uint32_t i0 = z * kGrid + x;
            const uint32_t i1 = i0 + 1u;
            const uint32_t i2 = i0 + kGrid;
            const uint32_t i3 = i2 + 1u;
            indices.push_back(i0);
            indices.push_back(i2);
            indices.push_back(i1);
            indices.push_back(i1);
            indices.push_back(i2);
            indices.push_back(i3);
        }
    }

    const uint32_t buildInput = static_cast<uint32_t>(BufferUsage::AccelerationStructureBuildInput |
                                                      BufferUsage::ShaderDeviceAddress | BufferUsage::Storage);
    const BufferHandle vb = CreateBufferWithData(*device, buildInput, verts.data(), verts.size() * sizeof(Vector3));
    const BufferHandle ib = CreateBufferWithData(*device, buildInput, indices.data(), indices.size() * sizeof(uint32_t));
    ASSERT_TRUE(vb.IsValid());
    ASSERT_TRUE(ib.IsValid());

    BlasTriangleGeometry largeGeom{};
    largeGeom.VertexAddress = device->GetBufferDeviceAddress(vb);
    largeGeom.VertexStrideBytes = sizeof(Vector3);
    largeGeom.MaxVertex = static_cast<uint32_t>(verts.size() - 1u);
    largeGeom.IndexAddress = device->GetBufferDeviceAddress(ib);
    largeGeom.IndexCount = static_cast<uint32_t>(indices.size());
    largeGeom.IndexKind = IndexType::Uint32;
    largeGeom.AllowCompaction = true;

    BlasTriangleGeometry smallGeom = largeGeom;
    smallGeom.IndexCount = 6u; // 2 triangles < 1024 threshold

    const AccelerationStructureHandle largeBlas = backend->CreateBlas(largeGeom);
    const AccelerationStructureHandle smallBlas = backend->CreateBlas(smallGeom);
    ASSERT_TRUE(largeBlas.IsValid());
    ASSERT_TRUE(smallBlas.IsValid());
    ASSERT_TRUE(backend->ReserveBlasScratch(largeBlas));
    ASSERT_TRUE(backend->ReserveBlasScratch(smallBlas));
    const uint64_t bytesBefore = backend->GetTotalBlasMemoryBytes();

    {
        auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
        cl->Begin();
        backend->RecordPreBuildBarrier(*cl);
        const std::array<BlasBuildRequest, 2> batch = {{{largeBlas, largeGeom, false}, {smallBlas, smallGeom, false}}};
        backend->RecordBlasBuildBatch(*cl, batch);
        cl->End();
        device->ExecuteCommandLists({cl.get()});
        device->WaitForIdle();
    }

    for (int i = 0; i < 4; ++i)
        backend->CollectGarbage();

    std::vector<BlasCompactionOp> ops;
    backend->PreparePendingCompactions(ops);
    EXPECT_EQ(ops.size(), 1u) << "only the >=1024-triangle static BLAS should compact";
    EXPECT_GE(backend->GetCompactedBlasCount(), 1u);
    EXPECT_LE(backend->GetTotalBlasMemoryBytes(), bytesBefore);

    if (!ops.empty())
    {
        auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
        cl->Begin();
        backend->RecordBlasCompactions(*cl, ops);
        cl->End();
        device->ExecuteCommandLists({cl.get()});
        device->WaitForIdle();
    }

    backend->DestroyBlas(smallBlas);
    backend->DestroyBlas(largeBlas);
    device->DestroyBuffer(ib);
    device->DestroyBuffer(vb);
    device->Shutdown();
}

#endif // RENDERING_HAS_SHADERC && RENDERING_ENABLE_SPIRV_REFLECTION

// A pixel quad shares the soft shadow search where this is true. SPIRV-Cross writes the search's quad swaps as
// quad_shuffle_xor and its ballot as simd_ballot (ShippedSurfaceCompose.ShadowedSurfaceCompilesBothBlockerSearchForms),
// so the capability is whether this device's compiler builds a fragment function with both.
TEST(MetalDeviceCapabilities, FragmentQuadOperationsAreWhatTheCompilerBuilds)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    static constexpr const char* kSource = R"(#include <metal_stdlib>
using namespace metal;
fragment float4 quadSearch(float4 position [[position]], uint lane [[thread_index_in_simdgroup]])
{
    float across = quad_shuffle_xor(position.x, 1u);
    simd_vote active = simd_ballot(true);
    return float4(across, float(static_cast<simd_vote::vote_t>(active) & 15u), float(lane), 1.0);
}
)";
    NS::Error* error = nullptr;
    MTL::Library* library = static_cast<MetalDevice&>(*device).GetMTLDevice()->newLibrary(
        NS::String::string(kSource, NS::UTF8StringEncoding), nullptr, &error);
    MTL::Function* function = library != nullptr ? library->newFunction(NS::String::string("quadSearch",
                                                                                           NS::UTF8StringEncoding))
                                                 : nullptr;
    const bool built = function != nullptr;
    EXPECT_EQ(device->GetCapabilities().supportsFragmentQuadOperations, built)
        << (error != nullptr ? error->localizedDescription()->utf8String() : "built");
    if (function != nullptr)
        function->release();
    if (library != nullptr)
        library->release();
    device->Shutdown();
}

// Creating and destroying a descriptor set past the 8-bit generation count must keep
// reusing the freed slot instead of retiring it and growing storage without bound, while
// every prior handle stays invalid.
TEST(MetalDescriptorSets, RepeatedCreateAndDestroyReusesSlotPastEightBitGenerationRange)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    auto& metal = static_cast<MetalDevice&>(*device);

    DescriptorSetDesc desc{};
    desc.transient = true;
    desc.debugName = "DescriptorReuseTest";
    DescriptorBinding binding{};
    binding.binding = 0;
    binding.type = DescriptorType::UniformBuffer;
    binding.count = 1;
    binding.shaderStages = kShaderStageVertex;
    desc.layout.bindings.push_back(binding);

    const DescriptorSetHandle first = device->CreateDescriptorSet(desc);
    ASSERT_TRUE(first.IsValid());
    const MetalDescriptorSet* const firstSlot = metal.GetMetalDescriptorSet(first);
    ASSERT_NE(firstSlot, nullptr);
    device->DestroyDescriptorSet(first);
    ASSERT_EQ(metal.GetMetalDescriptorSet(first), nullptr);

    constexpr uint32_t kCycles = 1024u;
    std::vector<DescriptorSetHandle> stale;
    stale.reserve(kCycles + 1u);
    stale.push_back(first);

    for (uint32_t cycle = 0; cycle < kCycles; ++cycle)
    {
        const DescriptorSetHandle handle = device->CreateDescriptorSet(desc);
        ASSERT_TRUE(handle.IsValid()) << "cycle=" << cycle;
        const MetalDescriptorSet* const slot = metal.GetMetalDescriptorSet(handle);
        ASSERT_EQ(slot, firstSlot) << "descriptor set slot retired instead of being reused at cycle " << cycle;
        for (const DescriptorSetHandle old : stale)
        {
            ASSERT_EQ(metal.GetMetalDescriptorSet(old), nullptr)
                << "stale descriptor set handle resurrected at cycle " << cycle;
        }
        device->DestroyDescriptorSet(handle);
        ASSERT_EQ(metal.GetMetalDescriptorSet(handle), nullptr);
        stale.push_back(handle);
    }

    device->Shutdown();
}

// A render pass that declares mayDrawIndirectCount == false encodes no indirect-count translation pass.
TEST(MetalCommandList, NonIndirectRenderPassSkipsIndirectCountTranslation)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    TextureDesc targetDesc{};
    targetDesc.width = 16;
    targetDesc.height = 16;
    targetDesc.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    targetDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget);
    const TextureHandle target = device->CreateTexture(targetDesc);
    ASSERT_TRUE(target.IsValid());

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    RenderPassDesc rp{};
    rp.colorTargets[0] = target;
    rp.colorTargetCount = 1;
    rp.mayDrawIndirectCount = false;

    cl->Begin();
    cl->BeginRenderPass(rp);
    cl->EndRenderPass();
    cl->End();

#if GE_DEBUG_INSTRUMENTATION
    auto& metalDevice = static_cast<MetalDevice&>(*device);
    const auto getTranslationCount = [&]() -> uint64_t {
        return metalDevice.UsesMetal4()
                   ? static_cast<Metal4CommandList*>(cl.get())->DebugGetIndirectCountTranslationCount()
                   : static_cast<MetalCommandList*>(cl.get())->DebugGetIndirectCountTranslationCount();
    };
    EXPECT_EQ(getTranslationCount(), 0u);
#endif

    rp.mayDrawIndirectCount = true;
    cl->Begin();
    cl->BeginRenderPass(rp);
    cl->EndRenderPass();
    cl->End();

#if GE_DEBUG_INSTRUMENTATION
    EXPECT_EQ(getTranslationCount(), 1u);
#endif

    device->DestroyTexture(target);
    device->Shutdown();
}

// Building a MetalSubmitQueue::Submit for common queue submits keeps entries inline with no heap request.
TEST(MetalSubmitQueue, SubmitStoresInlineEntriesWithoutAllocating)
{
    MetalSubmitQueue::Submit submit;
    submit.Buffers.reserve(1);
    const GameEngine::Memory::AllocationCountScope scope(GameEngine::Memory::CountWindow::ThisThread);
    submit.Waits.PushBack({nullptr, 1u});
    submit.Buffers.push_back(nullptr);
    submit.Signals.PushBack({nullptr, 2u});
    const uint64_t allocations = scope.Count();
    EXPECT_EQ(allocations, 0u);
}

// Compute-written texture barriers issued after BeginEvent/EndEvent closed the compute encoder must
// still stage a consumer queue barrier with device visibility for subsequent passes.
TEST(Metal4CommandList, ComputeTextureWriteBarrierStagesDeviceVisibilityAcrossPassEvents)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device || !MetalDeviceTestAccess::UsesMetal4(*device))
    {
        GTEST_SKIP() << "Requires the Metal 4 command path";
    }

    TextureDesc desc{};
    desc.width = 16;
    desc.height = 16;
    desc.mipLevels = 2;
    desc.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    desc.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource);
    const TextureHandle texture = device->CreateTexture(desc);
    ASSERT_TRUE(texture.IsValid());

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    auto* metal4 = static_cast<Metal4CommandList*>(cl.get());
    ASSERT_NE(metal4, nullptr);

    // Compute -> Fragment across pass events when the producer recorded an initial write phase.
    cl->Begin();
    cl->BeginEvent("ShadowMinMaxPyramid.Level2");
    ResourceBarrier initWrite = ResourceBarrier::CreateTextureBarrier(
        texture, ResourceState::Undefined, ResourceState::UnorderedAccess, 0u, 2u, 0u, 1u);
    initWrite.dstStageMask = static_cast<uint64_t>(PipelineStageMask::ComputeShader);
    initWrite.dstAccessMask = static_cast<uint64_t>(ResourceAccessMask::ShaderWrite);
    cl->Barrier(initWrite);
    ASSERT_NE(metal4->EnsureComputeEncoder(), nullptr);
    cl->EndEvent();
    cl->BeginEvent("RenderEntities");
    ResourceBarrier toFragment = ResourceBarrier::CreateTextureBarrier(
        texture, ResourceState::UnorderedAccess, ResourceState::ShaderResource, 0u, 2u, 0u, 1u);
    toFragment.srcStageMask = static_cast<uint64_t>(PipelineStageMask::ComputeShader);
    toFragment.dstStageMask = static_cast<uint64_t>(PipelineStageMask::GraphicsFragment);
    toFragment.srcAccessMask = static_cast<uint64_t>(ResourceAccessMask::ShaderWrite);
    toFragment.dstAccessMask = static_cast<uint64_t>(ResourceAccessMask::ShaderRead);
    cl->Barrier(toFragment);
    EXPECT_NE(MetalCommandListTestAccess::PendingBarrierAfter(*metal4) & MTL::StageDispatch, 0u);
    EXPECT_NE(MetalCommandListTestAccess::PendingBarrierBefore(*metal4) & MTL::StageFragment, 0u);
    cl->EndEvent();
    cl->End();

    // Compute -> Compute mip chain across pass events.
    cl->Begin();
    cl->BeginEvent("ShadowMinMaxPyramid.Level0");
    cl->Barrier(initWrite);
    ASSERT_NE(metal4->EnsureComputeEncoder(), nullptr);
    cl->EndEvent();
    cl->BeginEvent("ShadowMinMaxPyramid.Level1");
    ResourceBarrier toCompute = ResourceBarrier::CreateTextureBarrier(
        texture, ResourceState::UnorderedAccess, ResourceState::ShaderResource, 0u, 1u, 0u, 1u);
    toCompute.srcStageMask = static_cast<uint64_t>(PipelineStageMask::ComputeShader);
    toCompute.dstStageMask = static_cast<uint64_t>(PipelineStageMask::ComputeShader);
    toCompute.srcAccessMask = static_cast<uint64_t>(ResourceAccessMask::ShaderWrite);
    toCompute.dstAccessMask = static_cast<uint64_t>(ResourceAccessMask::ShaderRead);
    cl->Barrier(toCompute);
    EXPECT_NE(MetalCommandListTestAccess::PendingBarrierAfter(*metal4) & MTL::StageDispatch, 0u);
    EXPECT_NE(MetalCommandListTestAccess::PendingBarrierBefore(*metal4) & MTL::StageDispatch, 0u);
    cl->EndEvent();
    cl->End();

    device->DestroyTexture(texture);
    device->Shutdown();
}

// Independent RenderGraph passes must not inherit active resource phases from earlier passes
// and serialize on unrelated fences.
TEST(Metal4EncoderFences, IndependentRenderGraphPassesDoNotSerializeOnFences)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device || !MetalDeviceTestAccess::UsesMetal4(*device))
    {
        GTEST_SKIP() << "Requires the Metal 4 command path";
    }

    static const char* kWriteComp = R"(
#version 450
layout(local_size_x = 1) in;
layout(set = 0, binding = 0, std430) buffer Out { uint values[]; } uOut;
layout(push_constant) uniform Push { uint value; } uPush;
void main()
{
    uOut.values[0] = uPush.value;
}
)";
    static const char* kCopyAddComp = R"(
#version 450
layout(local_size_x = 1) in;
layout(set = 0, binding = 0, std430) readonly buffer Src { uint values[]; } uSrc;
layout(set = 0, binding = 1, std430) writeonly buffer Dst { uint values[]; } uDst;
void main()
{
    uDst.values[0] = uSrc.values[0] + 1u;
}
)";
    const std::vector<uint8_t> writeSpv = CompileGlsl(kWriteComp, shaderc_compute_shader, "fence_write.comp");
    const std::vector<uint8_t> copySpv = CompileGlsl(kCopyAddComp, shaderc_compute_shader, "fence_copy.comp");
    ASSERT_FALSE(writeSpv.empty());
    ASSERT_FALSE(copySpv.empty());

    DescriptorSetLayoutDesc writeLayout{};
    DescriptorBinding writeBinding{};
    writeBinding.binding = 0;
    writeBinding.type = DescriptorType::StorageBuffer;
    writeBinding.shaderStages = kShaderStageCompute;
    writeLayout.bindings.push_back(writeBinding);

    DescriptorSetLayoutDesc copyLayout{};
    copyLayout.bindings.push_back(writeBinding);
    DescriptorBinding dstBinding = writeBinding;
    dstBinding.binding = 1;
    copyLayout.bindings.push_back(dstBinding);

    PipelineDesc writeDesc{};
    writeDesc.type = PipelineType::Compute;
    writeDesc.computeShader = writeSpv;
    writeDesc.descriptorSetLayouts = {writeLayout};
    writeDesc.pushConstantRanges = {{"uPush", 0, sizeof(uint32_t)}};
    const PipelineHandle writePipe = device->CreatePipeline(writeDesc);

    PipelineDesc copyDesc{};
    copyDesc.type = PipelineType::Compute;
    copyDesc.computeShader = copySpv;
    copyDesc.descriptorSetLayouts = {copyLayout};
    const PipelineHandle copyPipe = device->CreatePipeline(copyDesc);
    ASSERT_TRUE(writePipe.IsValid() && copyPipe.IsValid());

    BufferDesc bd{};
    bd.size = 64;
    bd.usage = static_cast<uint32_t>(BufferUsage::Storage);
    bd.memoryUsage = BufferMemoryUsage::Readback;
    bd.flags = BufferCreateFlags::PersistentlyMapped;
    const BufferHandle bufA = device->CreateBuffer(bd);
    const BufferHandle bufB = device->CreateBuffer(bd);
    const BufferHandle bufC = device->CreateBuffer(bd);
    ASSERT_TRUE(bufA.IsValid() && bufB.IsValid() && bufC.IsValid());

    auto makeWriteSet = [&](BufferHandle buf) {
        DescriptorSetDesc sd{};
        sd.layout = writeLayout;
        DescriptorSetHandle set = device->CreateDescriptorSet(sd);
        device->UpdateStorageBufferBinding(set, 0, buf, 0, bd.size);
        return set;
    };
    const DescriptorSetHandle setA = makeWriteSet(bufA);
    const DescriptorSetHandle setB = makeWriteSet(bufB);
    DescriptorSetDesc csd{};
    csd.layout = copyLayout;
    const DescriptorSetHandle setC = device->CreateDescriptorSet(csd);
    device->UpdateStorageBufferBinding(setC, 0, bufA, 0, bd.size);
    device->UpdateStorageBufferBinding(setC, 1, bufC, 0, bd.size);
    ASSERT_TRUE(setA.IsValid() && setB.IsValid() && setC.IsValid());

    RenderGraph::RGResourcePool persistent(device.get());
    RenderGraph::RGTransientPool transient(device.get());
    RenderGraph::RGUploadRing ring(device.get(), 2, 4096);
    RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);

    ASSERT_TRUE(device->BeginFrame());
    frame.BeginFrame(0);
    const RenderGraph::RGBuffer rgA = frame.ImportExternalBuffer("BufA", bufA, bd.size);
    const RenderGraph::RGBuffer rgB = frame.ImportExternalBuffer("BufB", bufB, bd.size);
    const RenderGraph::RGBuffer rgC = frame.ImportExternalBuffer("BufC", bufC, bd.size);

    Metal4CommandList* recordedList = nullptr;
    uint32_t passBWaits = 999u;
    uint32_t passCWaits = 999u;

    frame.AddPass("PassA", 0, [&](RenderGraph::RGPassBuilder& p) { p.Write(rgA); },
                  [&](RenderGraph::RGContext& ctx) {
                      recordedList = static_cast<Metal4CommandList*>(ctx.Cmd);
                      const uint32_t val = 0x1111u;
                      ctx.Cmd->SetPipeline(writePipe);
                      ctx.Cmd->BindDescriptorSet(0, setA, writePipe);
                      ctx.Cmd->SetConstants(0, sizeof(val), &val);
                      ctx.Cmd->Dispatch(1, 1, 1);
                  });
    frame.AddPass("PassB", 1, [&](RenderGraph::RGPassBuilder& p) { p.Write(rgB); },
                  [&](RenderGraph::RGContext& ctx) {
                      const uint32_t val = 0x2222u;
                      ctx.Cmd->SetPipeline(writePipe);
                      ctx.Cmd->BindDescriptorSet(0, setB, writePipe);
                      ctx.Cmd->SetConstants(0, sizeof(val), &val);
                      ctx.Cmd->Dispatch(1, 1, 1);
                      passBWaits = MetalCommandListTestAccess::CurrentEncoderWaitCount(*recordedList);
                  });
    frame.AddPass("PassC", 2, [&](RenderGraph::RGPassBuilder& p) {
                      p.Read(rgA, RenderGraph::RGBufferRead::Storage);
                      p.Write(rgC);
                  },
                  [&](RenderGraph::RGContext& ctx) {
                      ctx.Cmd->SetPipeline(copyPipe);
                      ctx.Cmd->BindDescriptorSet(0, setC, copyPipe);
                      ctx.Cmd->Dispatch(1, 1, 1);
                      passCWaits = MetalCommandListTestAccess::CurrentEncoderWaitCount(*recordedList);
                  });
    frame.MarkOutput(rgB);
    frame.MarkOutput(rgC);
    frame.Execute();
    device->FinalizeFrame();
    device->WaitForIdle();

    ASSERT_NE(recordedList, nullptr);
    EXPECT_EQ(passBWaits, 0u) << "independent PassB must wait on zero fences";
    EXPECT_EQ(passCWaits, 1u) << "PassC must wait only on PassA, not independent PassB";
    EXPECT_EQ(MetalCommandListTestAccess::TotalFenceWaits(*recordedList), 1u);

    const auto* mappedB = static_cast<const uint32_t*>(device->MapBuffer(bufB));
    const auto* mappedC = static_cast<const uint32_t*>(device->MapBuffer(bufC));
    ASSERT_NE(mappedB, nullptr);
    ASSERT_NE(mappedC, nullptr);
    EXPECT_EQ(mappedB[0], 0x2222u);
    EXPECT_EQ(mappedC[0], 0x1112u);
    device->UnmapBuffer(bufB);
    device->UnmapBuffer(bufC);

    device->DestroyDescriptorSet(setA);
    device->DestroyDescriptorSet(setB);
    device->DestroyDescriptorSet(setC);
    device->DestroyPipeline(writePipe);
    device->DestroyPipeline(copyPipe);
    device->DestroyBuffer(bufA);
    device->DestroyBuffer(bufB);
    device->DestroyBuffer(bufC);
    device->Shutdown();
}

// Multi-pass reads of a resource across an unrelated pass without a repeat barrier must keep both
// readers registered so a later write waits on every reader (WAR), while the unrelated pass waits on none.
TEST(Metal4EncoderFences, MultiPassReadAndWriteAfterReadOrderWithoutRepeatBarrier)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device || !MetalDeviceTestAccess::UsesMetal4(*device))
    {
        GTEST_SKIP() << "Requires the Metal 4 command path";
    }

    static const char* kSpinWriteComp = R"(
#version 450
layout(local_size_x = 1) in;
layout(set = 0, binding = 0, std430) buffer Out { uint values[]; } uOut;
layout(push_constant) uniform Push { uint value; uint spins; } uPush;
void main()
{
    uint spin = 0u;
    for (uint i = 0u; i < uPush.spins; ++i)
        spin = spin * 1664525u + 1013904223u;
    uOut.values[0] = uPush.value + (spin == 0xFFFFFFFFu ? 1u : 0u);
}
)";
    static const char* kSpinCopyComp = R"(
#version 450
layout(local_size_x = 1) in;
layout(set = 0, binding = 0, std430) readonly buffer Src { uint values[]; } uSrc;
layout(set = 0, binding = 1, std430) writeonly buffer Dst { uint values[]; } uDst;
layout(push_constant) uniform Push { uint spins; } uPush;
void main()
{
    uint spin = 0u;
    for (uint i = 0u; i < uPush.spins; ++i)
        spin = spin * 1664525u + 1013904223u;
    uDst.values[0] = uSrc.values[0] + (spin == 0xFFFFFFFFu ? 1u : 0u);
}
)";
    const std::vector<uint8_t> writeSpv = CompileGlsl(kSpinWriteComp, shaderc_compute_shader, "war_write.comp");
    const std::vector<uint8_t> copySpv = CompileGlsl(kSpinCopyComp, shaderc_compute_shader, "war_copy.comp");
    ASSERT_FALSE(writeSpv.empty());
    ASSERT_FALSE(copySpv.empty());

    DescriptorSetLayoutDesc writeLayout{};
    DescriptorBinding writeBinding{};
    writeBinding.binding = 0;
    writeBinding.type = DescriptorType::StorageBuffer;
    writeBinding.shaderStages = kShaderStageCompute;
    writeLayout.bindings.push_back(writeBinding);

    DescriptorSetLayoutDesc copyLayout{};
    copyLayout.bindings.push_back(writeBinding);
    DescriptorBinding dstBinding = writeBinding;
    dstBinding.binding = 1;
    copyLayout.bindings.push_back(dstBinding);

    PipelineDesc writeDesc{};
    writeDesc.type = PipelineType::Compute;
    writeDesc.computeShader = writeSpv;
    writeDesc.descriptorSetLayouts = {writeLayout};
    writeDesc.pushConstantRanges = {{"uPush", 0, sizeof(uint32_t) * 2u}};
    const PipelineHandle writePipe = device->CreatePipeline(writeDesc);

    PipelineDesc copyDesc{};
    copyDesc.type = PipelineType::Compute;
    copyDesc.computeShader = copySpv;
    copyDesc.descriptorSetLayouts = {copyLayout};
    copyDesc.pushConstantRanges = {{"uPush", 0, sizeof(uint32_t)}};
    const PipelineHandle copyPipe = device->CreatePipeline(copyDesc);
    ASSERT_TRUE(writePipe.IsValid() && copyPipe.IsValid());

    BufferDesc bd{};
    bd.size = 64;
    bd.usage = static_cast<uint32_t>(BufferUsage::Storage);
    bd.memoryUsage = BufferMemoryUsage::Readback;
    bd.flags = BufferCreateFlags::PersistentlyMapped;
    const BufferHandle bufT = device->CreateBuffer(bd);
    const BufferHandle bufX = device->CreateBuffer(bd);
    const BufferHandle out1 = device->CreateBuffer(bd);
    const BufferHandle out3 = device->CreateBuffer(bd);
    ASSERT_TRUE(bufT.IsValid() && bufX.IsValid() && out1.IsValid() && out3.IsValid());

    auto makeWriteSet = [&](BufferHandle buf) {
        DescriptorSetDesc sd{};
        sd.layout = writeLayout;
        DescriptorSetHandle set = device->CreateDescriptorSet(sd);
        device->UpdateStorageBufferBinding(set, 0, buf, 0, bd.size);
        return set;
    };
    auto makeCopySet = [&](BufferHandle src, BufferHandle dst) {
        DescriptorSetDesc sd{};
        sd.layout = copyLayout;
        DescriptorSetHandle set = device->CreateDescriptorSet(sd);
        device->UpdateStorageBufferBinding(set, 0, src, 0, bd.size);
        device->UpdateStorageBufferBinding(set, 1, dst, 0, bd.size);
        return set;
    };
    const DescriptorSetHandle setT = makeWriteSet(bufT);
    const DescriptorSetHandle setX = makeWriteSet(bufX);
    const DescriptorSetHandle setOut1 = makeCopySet(bufT, out1);
    const DescriptorSetHandle setOut3 = makeCopySet(bufT, out3);

    RenderGraph::RGResourcePool persistent(device.get());
    RenderGraph::RGTransientPool transient(device.get());
    RenderGraph::RGUploadRing ring(device.get(), 2, 4096);
    RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);

    ASSERT_TRUE(device->BeginFrame());
    frame.BeginFrame(0);
    const RenderGraph::RGBuffer rgT = frame.ImportExternalBuffer("T", bufT, bd.size);
    const RenderGraph::RGBuffer rgX = frame.ImportExternalBuffer("X", bufX, bd.size);
    const RenderGraph::RGBuffer rgOut1 = frame.ImportExternalBuffer("Out1", out1, bd.size);
    const RenderGraph::RGBuffer rgOut3 = frame.ImportExternalBuffer("Out3", out3, bd.size);

    Metal4CommandList* recordedList = nullptr;
    uint32_t pass2Waits = 999u;
    uint32_t pass4Waits = 999u;

    frame.AddPass("Pass0WriteT1", 0, [&](RenderGraph::RGPassBuilder& p) { p.Write(rgT); },
                  [&](RenderGraph::RGContext& ctx) {
                      recordedList = static_cast<Metal4CommandList*>(ctx.Cmd);
                      const uint32_t push[2] = {0x1111u, 0u};
                      ctx.Cmd->SetPipeline(writePipe);
                      ctx.Cmd->BindDescriptorSet(0, setT, writePipe);
                      ctx.Cmd->SetConstants(0, sizeof(push), push);
                      ctx.Cmd->Dispatch(1, 1, 1);
                  });
    frame.AddPass("Pass1ReadT", 1, [&](RenderGraph::RGPassBuilder& p) {
                      p.Read(rgT, RenderGraph::RGBufferRead::Storage);
                      p.Write(rgOut1);
                  },
                  [&](RenderGraph::RGContext& ctx) {
                      const uint32_t spins = 4096u;
                      ctx.Cmd->SetPipeline(copyPipe);
                      ctx.Cmd->BindDescriptorSet(0, setOut1, copyPipe);
                      ctx.Cmd->SetConstants(0, sizeof(spins), &spins);
                      ctx.Cmd->Dispatch(1, 1, 1);
                  });
    frame.AddPass("Pass2WriteUnrelatedX", 2, [&](RenderGraph::RGPassBuilder& p) { p.Write(rgX); },
                  [&](RenderGraph::RGContext& ctx) {
                      const uint32_t push[2] = {0x3333u, 0u};
                      ctx.Cmd->SetPipeline(writePipe);
                      ctx.Cmd->BindDescriptorSet(0, setX, writePipe);
                      ctx.Cmd->SetConstants(0, sizeof(push), push);
                      ctx.Cmd->Dispatch(1, 1, 1);
                      pass2Waits = MetalCommandListTestAccess::CurrentEncoderWaitCount(*recordedList);
                  });
    frame.AddPass("Pass3ReadTAgain", 3, [&](RenderGraph::RGPassBuilder& p) {
                      p.Read(rgT, RenderGraph::RGBufferRead::Storage);
                      p.Write(rgOut3);
                  },
                  [&](RenderGraph::RGContext& ctx) {
                      const uint32_t spins = 8192u;
                      ctx.Cmd->SetPipeline(copyPipe);
                      ctx.Cmd->BindDescriptorSet(0, setOut3, copyPipe);
                      ctx.Cmd->SetConstants(0, sizeof(spins), &spins);
                      ctx.Cmd->Dispatch(1, 1, 1);
                  });
    frame.AddPass("Pass4OverwriteT", 4, [&](RenderGraph::RGPassBuilder& p) { p.Write(rgT); },
                  [&](RenderGraph::RGContext& ctx) {
                      const uint32_t push[2] = {0x2222u, 0u};
                      ctx.Cmd->SetPipeline(writePipe);
                      ctx.Cmd->BindDescriptorSet(0, setT, writePipe);
                      ctx.Cmd->SetConstants(0, sizeof(push), push);
                      ctx.Cmd->Dispatch(1, 1, 1);
                      pass4Waits = MetalCommandListTestAccess::CurrentEncoderWaitCount(*recordedList);
                  });

    frame.MarkOutput(rgOut1);
    frame.MarkOutput(rgOut3);
    frame.MarkOutput(rgX);
    frame.MarkOutput(rgT);
    frame.Execute();
    device->FinalizeFrame();
    device->WaitForIdle();

    EXPECT_EQ(pass2Waits, 0u) << "unrelated Pass2 must not wait on Pass0/Pass1";
    EXPECT_GE(pass4Waits, 2u) << "Pass4 write must wait on earlier readers/writers of T";

    const auto* m1 = static_cast<const uint32_t*>(device->MapBuffer(out1));
    const auto* m3 = static_cast<const uint32_t*>(device->MapBuffer(out3));
    const auto* mT = static_cast<const uint32_t*>(device->MapBuffer(bufT));
    const auto* mX = static_cast<const uint32_t*>(device->MapBuffer(bufX));
    ASSERT_TRUE(m1 != nullptr && m3 != nullptr && mT != nullptr && mX != nullptr);
    EXPECT_EQ(m1[0], 0x1111u);
    EXPECT_EQ(m3[0], 0x1111u);
    EXPECT_EQ(mT[0], 0x2222u);
    EXPECT_EQ(mX[0], 0x3333u);
    device->UnmapBuffer(out1);
    device->UnmapBuffer(out3);
    device->UnmapBuffer(bufT);
    device->UnmapBuffer(bufX);

    device->DestroyDescriptorSet(setT);
    device->DestroyDescriptorSet(setX);
    device->DestroyDescriptorSet(setOut1);
    device->DestroyDescriptorSet(setOut3);
    device->DestroyPipeline(writePipe);
    device->DestroyPipeline(copyPipe);
    device->DestroyBuffer(bufT);
    device->DestroyBuffer(bufX);
    device->DestroyBuffer(out1);
    device->DestroyBuffer(out3);
    device->Shutdown();
}

// Recording DrawIndexedIndirectCount inside a render pass with mayDrawIndirectCount == false asserts in debug builds.
TEST(MetalCommandListDeathTest, DrawIndexedIndirectCountWithoutIndirectPassFlagAsserts)
{
#ifdef NDEBUG
    GTEST_SKIP() << "the check runs in debug builds only";
#else
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    TextureDesc targetDesc{};
    targetDesc.width = 16;
    targetDesc.height = 16;
    targetDesc.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    targetDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget);
    const TextureHandle target = device->CreateTexture(targetDesc);
    ASSERT_TRUE(target.IsValid());

    const std::array<uint32_t, 5> zeroDraw{};
    const uint32_t drawCount = 1u;
    const std::array<uint16_t, 3> indices{0u, 1u, 2u};
    const BufferHandle recordBuffer = CreateBufferWithData(
        *device, static_cast<uint32_t>(BufferUsage::Indirect | BufferUsage::TransferDst), zeroDraw.data(),
        sizeof(zeroDraw));
    const BufferHandle countBuffer = CreateBufferWithData(
        *device, static_cast<uint32_t>(BufferUsage::Indirect | BufferUsage::TransferDst), &drawCount,
        sizeof(drawCount));
    const BufferHandle indexBuffer = CreateBufferWithData(
        *device, static_cast<uint32_t>(BufferUsage::Index | BufferUsage::TransferDst), indices.data(), sizeof(indices));
    ASSERT_TRUE(recordBuffer.IsValid());
    ASSERT_TRUE(countBuffer.IsValid());
    ASSERT_TRUE(indexBuffer.IsValid());

    auto commandList = device->CreateCommandList(IDevice::QueueType::Graphics);
    RenderPassDesc renderPass{};
    renderPass.colorTargets[0] = target;
    renderPass.colorTargetCount = 1;
    renderPass.mayDrawIndirectCount = false;

    ASSERT_TRUE(device->BeginFrame());
    commandList->Begin();
    commandList->BeginRenderPass(renderPass);
    commandList->SetIndexBuffer(indexBuffer, IndexType::Uint16);
    EXPECT_DEATH(commandList->DrawIndexedIndirectCount(recordBuffer, countBuffer, 1u, sizeof(zeroDraw), 0u, 0u),
                 "RGBufferRead::Indirect");
    commandList->EndRenderPass();
    commandList->End();
    device->ExecuteCommandLists({commandList.get()});
    device->FinalizeFrame();
    device->WaitForIdle();

    device->DestroyBuffer(indexBuffer);
    device->DestroyBuffer(countBuffer);
    device->DestroyBuffer(recordBuffer);
    device->DestroyTexture(target);
    device->Shutdown();
#endif
}

namespace
{
// The median and the 95th percentile of one list of frame times.
struct FrameTimeSpread
{
    double Median = 0.0;
    double P95 = 0.0;
};

FrameTimeSpread SpreadOfFrameTimes(std::vector<double> times)
{
    std::sort(times.begin(), times.end());
    return {times[times.size() / 2], times[(times.size() * 95) / 100]};
}

double MillisecondsBetween(std::chrono::steady_clock::time_point from, std::chrono::steady_clock::time_point to)
{
    return std::chrono::duration<double, std::milli>(to - from).count();
}
} // namespace

// Measures the CPU time a frame of kDraws indirect-count draws takes on Metal to record, submit and end; no GPU wait
// is in a timed span. A Release bench, not a gate: run it by name with --gtest_also_run_disabled_tests. It uses only
// backend API that older trees also have, so one file times both sides of a change.
TEST(MetalIndirectCountBench, DISABLED_RecordSubmitAndFrameEndMilliseconds)
{
    constexpr uint32_t kDraws = 4000;
    constexpr uint32_t kWarmFrames = 30;
    constexpr uint32_t kFrames = 300;
    using Clock = std::chrono::steady_clock;

    auto device = CreateHeadlessMetalDevice();
    if (!device)
    {
        GTEST_SKIP() << "Metal backend unavailable";
    }
    const StripQuadScene scene = CreateStripQuadScene(*device);
    ASSERT_TRUE(scene.Pipeline.IsValid());
    const DrawRecord record{4u, 1u, 0u, 0, 0u};
    const uint32_t drawCount = 1u;
    const BufferHandle recordBuffer = CreateBufferWithData(
        *device, static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::Indirect), &record, sizeof(record));
    const BufferHandle countBuffer = CreateBufferWithData(
        *device, static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::Indirect), &drawCount, sizeof(drawCount));
    ASSERT_TRUE(recordBuffer.IsValid());
    ASSERT_TRUE(countBuffer.IsValid());

    std::vector<double> recordMs;
    std::vector<double> submitMs;
    std::vector<double> frameEndMs;
    std::vector<double> sumMs;
    for (uint32_t frame = 0; frame < kWarmFrames + kFrames; ++frame)
    {
        ASSERT_TRUE(device->BeginFrame());
        auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
        const Clock::time_point recordBegin = Clock::now();
        cl->Begin();
        BeginStripQuadPass(*cl, scene);
        for (uint32_t draw = 0; draw < kDraws; ++draw)
        {
            cl->DrawIndexedIndirectCount(recordBuffer, countBuffer, 1, sizeof(DrawRecord));
        }
        cl->EndRenderPass();
        cl->End();
        const Clock::time_point submitBegin = Clock::now();
        device->ExecuteCommandLists({cl.get()});
        const Clock::time_point submitEnd = Clock::now();
        device->WaitForIdle();
        const Clock::time_point frameEndBegin = Clock::now();
        device->FinalizeFrame();
        const Clock::time_point frameEndEnd = Clock::now();
        if (frame < kWarmFrames)
        {
            continue;
        }
        recordMs.push_back(MillisecondsBetween(recordBegin, submitBegin));
        submitMs.push_back(MillisecondsBetween(submitBegin, submitEnd));
        frameEndMs.push_back(MillisecondsBetween(frameEndBegin, frameEndEnd));
        sumMs.push_back(recordMs.back() + submitMs.back() + frameEndMs.back());
    }

    const FrameTimeSpread recordSpread = SpreadOfFrameTimes(recordMs);
    const FrameTimeSpread submitSpread = SpreadOfFrameTimes(submitMs);
    const FrameTimeSpread frameEndSpread = SpreadOfFrameTimes(frameEndMs);
    const FrameTimeSpread sumSpread = SpreadOfFrameTimes(sumMs);
    // The test program does not start the logger, and until the logger starts, it drops Info lines. The bench
    // starts the logger and flushes it, so the result line is in the output before the test ends.
    Logger::Log::Initialize({.GlobalMinLevel = Logger::LogLevel::Info});
    Logger::Log::Info("[metal-indirect-count-bench] draws={} frames={} record_p50_ms={:.4f} record_p95_ms={:.4f} "
                      "submit_p50_ms={:.4f} submit_p95_ms={:.4f} frame_end_p50_ms={:.4f} frame_end_p95_ms={:.4f} "
                      "cpu_p50_ms={:.4f} cpu_p95_ms={:.4f}",
                      kDraws, kFrames, recordSpread.Median, recordSpread.P95, submitSpread.Median, submitSpread.P95,
                      frameEndSpread.Median, frameEndSpread.P95, sumSpread.Median, sumSpread.P95);
    Logger::Log::Flush();

    device->DestroyBuffer(countBuffer);
    device->DestroyBuffer(recordBuffer);
    DestroyStripQuadScene(*device, scene);
    device->Shutdown();
}

TEST(MetalRenderGraph, AliasedDisjointTransientsPreserveIndependentOutputsOnMetal4AndMetal3)
{
    for (const bool disableMetal4 : {false, true})
    {
        const GameEngine::Rendering::Tests::ScopedEnvVar metalMode("GE_METAL_DISABLE_METAL4",
                                                                   disableMetal4 ? "1" : "0");
        auto device = CreateHeadlessMetalDevice();
        if (!device)
            GTEST_SKIP() << "Metal backend unavailable";

        RenderGraph::RGResourcePool persistent(device.get());
        RenderGraph::RGTransientPool transient(device.get());
        RenderGraph::RGUploadRing ring(device.get(), 2, 65536);
        RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);
        frame.BeginFrame(0);

        constexpr uint32_t kSize = 8;
        TextureDesc td{};
        td.width = kSize;
        td.height = kSize;
        td.mipLevels = 1;
        td.arrayLayers = 1;
        td.sampleCount = 1;
        td.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
        td.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource |
                                         TextureUsage::TransferSrc | TextureUsage::TransferDst);
        td.debugName = "AliasGpu.Transient";

        const RenderGraph::RGTexture t1 = frame.CreateTexture("AliasGpu.T1", td);
        const RenderGraph::RGTexture t2 = frame.CreateTexture("AliasGpu.T2", td);
        const RenderGraph::RGTexture outA = frame.ImportPersistentTexture("AliasGpu.OutA", td);
        const RenderGraph::RGTexture outB = frame.ImportPersistentTexture("AliasGpu.OutB", td);

        frame.AddPass("ClearT1Red", 0,
                      [t1](RenderGraph::RGPassBuilder& p)
                      {
                          RenderGraph::RGAttachmentOps ops{};
                          ops.Load = RenderGraph::RGLoadOp::Clear;
                          ops.Store = RenderGraph::RGStoreOp::Store;
                          ops.Clear.Color = GameEngine::ColorLinear(1.0f, 0.0f, 0.0f, 1.0f);
                          p.AttachColor(0, t1, ops);
                      },
                      [](RenderGraph::RGContext&) {});

        frame.AddPass("CopyT1ToOutA", 0,
                      [t1, outA](RenderGraph::RGPassBuilder& p)
                      {
                          p.Read(t1, RenderGraph::RGTextureRead::CopySrc);
                          p.Write(outA, RenderGraph::RGTextureWrite::CopyDst);
                      },
                      [t1, outA](RenderGraph::RGContext& ctx)
                      { ctx.Cmd->CopyTexture(ctx.GetTexture(t1), ctx.GetTexture(outA)); });

        frame.AddPass("ClearT2Green", 0,
                      [t2, outA](RenderGraph::RGPassBuilder& p)
                      {
                          p.Read(outA, RenderGraph::RGTextureRead::Sampled);
                          RenderGraph::RGAttachmentOps ops{};
                          ops.Load = RenderGraph::RGLoadOp::Clear;
                          ops.Store = RenderGraph::RGStoreOp::Store;
                          ops.Clear.Color = GameEngine::ColorLinear(0.0f, 1.0f, 0.0f, 1.0f);
                          p.AttachColor(0, t2, ops);
                      },
                      [](RenderGraph::RGContext&) {});

        frame.AddPass("CopyT2ToOutB", 0,
                      [t2, outB](RenderGraph::RGPassBuilder& p)
                      {
                          p.Read(t2, RenderGraph::RGTextureRead::CopySrc);
                          p.Write(outB, RenderGraph::RGTextureWrite::CopyDst);
                      },
                      [t2, outB](RenderGraph::RGContext& ctx)
                      { ctx.Cmd->CopyTexture(ctx.GetTexture(t2), ctx.GetTexture(outB)); });

        frame.MarkOutput(outA);
        frame.MarkOutput(outB);
        frame.Execute();
        device->WaitForIdle();

        EXPECT_EQ(frame.PhysicalTexture(t1), frame.PhysicalTexture(t2)) << "disableMetal4=" << disableMetal4;
        EXPECT_EQ(frame.Stats().AliasedTransientTextures, 1u) << "disableMetal4=" << disableMetal4;

        const std::vector<uint8_t> bytesA =
            ReadBackSubresource(*device, frame.PhysicalTexture(outA), 0, 0, kSize, kSize, 4);
        const std::vector<uint8_t> bytesB =
            ReadBackSubresource(*device, frame.PhysicalTexture(outB), 0, 0, kSize, kSize, 4);
        ASSERT_EQ(bytesA.size(), kSize * kSize * 4);
        ASSERT_EQ(bytesB.size(), kSize * kSize * 4);
        EXPECT_EQ(bytesA[0], 255u) << "disableMetal4=" << disableMetal4;
        EXPECT_EQ(bytesA[1], 0u) << "disableMetal4=" << disableMetal4;
        EXPECT_EQ(bytesB[0], 0u) << "disableMetal4=" << disableMetal4;
        EXPECT_EQ(bytesB[1], 255u) << "disableMetal4=" << disableMetal4;

        device->Shutdown();
    }
}

TEST(MetalRenderGraph, MakeWindowRGFrameEnablesDedicatedAsyncComputeByDefault)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
        GTEST_SKIP() << "Metal backend unavailable";

    EXPECT_TRUE(device->HasDedicatedComputeQueue());
    auto windowFrame = RenderGraph::MakeWindowRGFrame(*device);
    ASSERT_NE(windowFrame.Frame, nullptr);
    auto& frame = *windowFrame.Frame;
    frame.BeginFrame(0);

    TextureDesc td{};
    td.width = 8;
    td.height = 8;
    td.mipLevels = 1;
    td.arrayLayers = 1;
    td.sampleCount = 1;
    td.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    td.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource |
                                     TextureUsage::UnorderedAccess);

    const RenderGraph::RGTexture gfxA = frame.CreateTexture("Async.GfxA", td);
    const RenderGraph::RGTexture gfxB = frame.CreateTexture("Async.GfxB", td);
    const RenderGraph::RGTexture cmpOut = frame.CreateTexture("Async.Cmp", td);
    const RenderGraph::RGTexture finalOut = frame.CreateTexture("Async.Final", td);

    const auto pGfx1 = frame.AddPass("Gfx1", 0,
                                     [gfxA](RenderGraph::RGPassBuilder& p)
                                     {
                                         RenderGraph::RGAttachmentOps ops{};
                                         ops.Load = RenderGraph::RGLoadOp::Clear;
                                         ops.Store = RenderGraph::RGStoreOp::Store;
                                         p.AttachColor(0, gfxA, ops);
                                     },
                                     [](RenderGraph::RGContext&) {});
    const auto pGfx2 = frame.AddPass("Gfx2", 0,
                                     [gfxB](RenderGraph::RGPassBuilder& p)
                                     {
                                         RenderGraph::RGAttachmentOps ops{};
                                         ops.Load = RenderGraph::RGLoadOp::Clear;
                                         ops.Store = RenderGraph::RGStoreOp::Store;
                                         p.AttachColor(0, gfxB, ops);
                                     },
                                     [](RenderGraph::RGContext&) {});
    const auto pCmp = frame.AddComputePass("CmpOverlap", 0,
                                           [gfxA, cmpOut](RenderGraph::RGPassBuilder& p)
                                           {
                                               p.Read(gfxA, RenderGraph::RGTextureRead::Sampled);
                                               p.Write(cmpOut, RenderGraph::RGTextureWrite::Storage);
                                           },
                                           [](RenderGraph::RGContext&) {});
    frame.AddPass("GfxMerge", 0,
                  [gfxB, cmpOut, finalOut](RenderGraph::RGPassBuilder& p)
                  {
                      p.Read(gfxB, RenderGraph::RGTextureRead::Sampled);
                      p.Read(cmpOut, RenderGraph::RGTextureRead::Sampled);
                      RenderGraph::RGAttachmentOps ops{};
                      ops.Load = RenderGraph::RGLoadOp::Clear;
                      ops.Store = RenderGraph::RGStoreOp::Store;
                      p.AttachColor(0, finalOut, ops);
                  },
                  [](RenderGraph::RGContext&) {});
    (void)pGfx1;
    (void)pGfx2;
    frame.MarkOutput(finalOut);
    frame.Execute();
    device->WaitForIdle();

    EXPECT_EQ(frame.Graph().PassExecutionQueue(pCmp.Id), RenderGraph::RGQueue::Compute);
    EXPECT_GT(frame.Stats().SubmissionsMade, 1u);

    device->Shutdown();
}

TEST(Metal4Barriers, VisibilitySeparatesWriteAndExecutionOnlyHazards)
{
    ResourceBarrier writeBarrier{};
    writeBarrier.type = ResourceBarrier::Memory;
    writeBarrier.stateBefore = ResourceState::UnorderedAccess;
    writeBarrier.stateAfter = ResourceState::ShaderResource;
    writeBarrier.srcAccessMask = static_cast<uint64_t>(ResourceAccessMask::ShaderWrite);
    writeBarrier.dstAccessMask = static_cast<uint64_t>(ResourceAccessMask::ShaderRead);
    EXPECT_EQ(Metal4BarrierVisibility(writeBarrier), MTL4::VisibilityOptionDevice);

    ResourceBarrier executionOnlyBarrier{};
    executionOnlyBarrier.type = ResourceBarrier::Memory;
    executionOnlyBarrier.stateBefore = ResourceState::ShaderResource;
    executionOnlyBarrier.stateAfter = ResourceState::UnorderedAccess;
    executionOnlyBarrier.srcAccessMask = static_cast<uint64_t>(ResourceAccessMask::ShaderRead);
    executionOnlyBarrier.dstAccessMask = static_cast<uint64_t>(ResourceAccessMask::ShaderWrite);
    EXPECT_EQ(Metal4BarrierVisibility(executionOnlyBarrier), MTL4::VisibilityOptionNone);
}

TEST(Metal4Barriers, PendingBucketsPreserveIndependentProducerConsumerPairs)
{
    Metal4PendingBarrierBuckets buckets;
    buckets.Add(MTL::StageDispatch, MTL::StageDispatch, MTL4::VisibilityOptionDevice);
    buckets.Add(MTL::StageFragment, MTL::StageFragment, MTL4::VisibilityOptionNone);
    EXPECT_EQ(buckets.Count(), 2u);

    std::array<Metal4PendingBarrierEntry, Metal4PendingBarrierBuckets::kMaxBuckets> drained{};
    const uint32_t renderCount =
        buckets.DrainForEncoder(MTL::StageVertex | MTL::StageFragment, drained.data(), drained.size());
    ASSERT_EQ(renderCount, 1u);
    EXPECT_EQ(drained[0].After, MTL::StageFragment);
    EXPECT_EQ(drained[0].Before, MTL::StageFragment);
    EXPECT_EQ(drained[0].Visibility, MTL4::VisibilityOptionNone);

    // Compute bucket must remain untouched with Device visibility.
    EXPECT_EQ(buckets.Count(), 1u);
    EXPECT_EQ(buckets.AllAfterStages(), MTL::StageDispatch);
    EXPECT_EQ(buckets.AllBeforeStages(), MTL::StageDispatch);
    const uint32_t computeCount = buckets.DrainForEncoder(MTL::StageDispatch, drained.data(), drained.size());
    ASSERT_EQ(computeCount, 1u);
    EXPECT_EQ(drained[0].After, MTL::StageDispatch);
    EXPECT_EQ(drained[0].Before, MTL::StageDispatch);
    EXPECT_EQ(drained[0].Visibility, MTL4::VisibilityOptionDevice);
    EXPECT_TRUE(buckets.Empty());
}

TEST(Metal4Barriers, DispatchIndirectNarrowedToDispatchStage)
{
    const uint64_t computeIndirectMask =
        static_cast<uint64_t>(PipelineStageMask::DrawIndirect) |
        static_cast<uint64_t>(PipelineStageMask::ComputeShader);
    EXPECT_EQ(Metal4StagesForEngineMask(computeIndirectMask), MTL::StageDispatch);

    const uint64_t graphicsIndirectMask =
        static_cast<uint64_t>(PipelineStageMask::DrawIndirect) |
        static_cast<uint64_t>(PipelineStageMask::GraphicsVertex);
    const MTL::Stages graphicsStages = Metal4StagesForEngineMask(graphicsIndirectMask);
    EXPECT_NE(graphicsStages & MTL::StageVertex, 0u);
    EXPECT_NE(graphicsStages & MTL::StageObject, 0u);
    EXPECT_NE(graphicsStages & MTL::StageMesh, 0u);
    EXPECT_NE(graphicsStages & MTL::StageDispatch, 0u);
}

TEST(Metal4Timestamps, CommandBufferFallbackProducesValidRenderPassDuration)
{
    const GameEngine::Rendering::Tests::ScopedEnvVar metal4Mode("GE_METAL_DISABLE_METAL4", "0");
    const GameEngine::Rendering::Tests::ScopedEnvVar cbTimestamps("GE_METAL4_CB_RENDER_TIMESTAMPS", "1");
    auto device = CreateHeadlessMetalDevice();
    if (!device)
        GTEST_SKIP() << "Metal backend unavailable";
    const auto* metalDevice = dynamic_cast<const MetalDevice*>(device.get());
    ASSERT_NE(metalDevice, nullptr);
    if (!metalDevice->UsesMetal4())
        GTEST_SKIP() << "Requires Metal 4 command path";

    auto* pool = dynamic_cast<MetalQueryPool*>(device->GetQueryPool());
    ASSERT_NE(pool, nullptr);
    EXPECT_TRUE(pool->UsesCommandBufferRenderTimestamps());

    TextureDesc td{};
    td.width = 64;
    td.height = 64;
    td.mipLevels = 1;
    td.arrayLayers = 1;
    td.sampleCount = 1;
    td.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    td.usage = static_cast<uint32_t>(TextureUsage::RenderTarget);
    const TextureHandle target = device->CreateTexture(td);
    ASSERT_TRUE(target.IsValid());

    pool->BeginFrame(0);
    auto cmd = device->CreateCommandList(IDevice::QueueType::Graphics);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    const uint32_t beginQuery = pool->WriteTimestamp(cmd.get(), TimestampPoint::SpanBegin, "FallbackPassBegin");
    RenderPassDesc rp{};
    rp.colorTargetCount = 1;
    rp.colorTargets[0] = target;
    rp.clearColor[0] = true;
    rp.depthTarget = INVALID_TEXTURE_HANDLE;
    cmd->BeginRenderPass(rp);
    cmd->EndRenderPass();
    const uint32_t endQuery = pool->WriteTimestamp(cmd.get(), TimestampPoint::SpanEnd, "FallbackPassEnd");
    cmd->End();
    device->ExecuteCommandLists({cmd.get()});
    device->WaitForIdle();

    // BeginFrame(0) triggers ResolveSlice(0) for the completed submission.
    pool->BeginFrame(0);
    QueryResult beginResult{};
    QueryResult endResult{};
    ASSERT_TRUE(pool->GetTimestampResult(beginQuery, beginResult));
    ASSERT_TRUE(pool->GetTimestampResult(endQuery, endResult));
    EXPECT_TRUE(beginResult.Available);
    EXPECT_TRUE(endResult.Available);
    EXPECT_GT(beginResult.Value, 0u);
    EXPECT_GE(endResult.Value, beginResult.Value);

    device->DestroyTexture(target);
    device->Shutdown();
}

TEST(Metal4Timestamps, RenderPassDefaultTimestampsResolve)
{
    const GameEngine::Rendering::Tests::ScopedEnvVar metal4Mode("GE_METAL_DISABLE_METAL4", "0");
    const GameEngine::Rendering::Tests::ScopedEnvVar cbTimestamps("GE_METAL4_CB_RENDER_TIMESTAMPS", "0");
    auto device = CreateHeadlessMetalDevice();
    if (!device)
        GTEST_SKIP() << "Metal backend unavailable";
    const auto* metalDevice = dynamic_cast<const MetalDevice*>(device.get());
    ASSERT_NE(metalDevice, nullptr);
    if (!metalDevice->UsesMetal4())
        GTEST_SKIP() << "Requires Metal 4 command path";

    auto* pool = dynamic_cast<MetalQueryPool*>(device->GetQueryPool());
    ASSERT_NE(pool, nullptr);
    EXPECT_FALSE(pool->UsesCommandBufferRenderTimestamps());

    TextureDesc td{};
    td.width = 64;
    td.height = 64;
    td.mipLevels = 1;
    td.arrayLayers = 1;
    td.sampleCount = 1;
    td.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    td.usage = static_cast<uint32_t>(TextureUsage::RenderTarget);
    const TextureHandle target = device->CreateTexture(td);
    ASSERT_TRUE(target.IsValid());

    pool->BeginFrame(0);
    auto cmd = device->CreateCommandList(IDevice::QueueType::Graphics);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    const uint32_t beginQuery = pool->WriteTimestamp(cmd.get(), TimestampPoint::SpanBegin, "DefaultPassBegin");
    RenderPassDesc rp{};
    rp.colorTargetCount = 1;
    rp.colorTargets[0] = target;
    rp.clearColor[0] = true;
    rp.depthTarget = INVALID_TEXTURE_HANDLE;
    cmd->BeginRenderPass(rp);
    cmd->EndRenderPass();
    const uint32_t endQuery = pool->WriteTimestamp(cmd.get(), TimestampPoint::SpanEnd, "DefaultPassEnd");
    cmd->End();
    device->ExecuteCommandLists({cmd.get()});
    device->WaitForIdle();

    pool->BeginFrame(0);
    QueryResult beginResult{};
    QueryResult endResult{};
    const bool gotBegin = pool->GetTimestampResult(beginQuery, beginResult);
    const bool gotEnd = pool->GetTimestampResult(endQuery, endResult);
    if (gotBegin && gotEnd && beginResult.Available && endResult.Available)
    {
        EXPECT_GT(beginResult.Value, 0u);
        EXPECT_GE(endResult.Value, beginResult.Value);
    }
    else
    {
        EXPECT_GT(pool->GetUnwrittenMetal4RenderEncoderCount(), 0u);
    }

    device->DestroyTexture(target);
    device->Shutdown();
}

TEST(MetalSwapchainPolicy, PresentMinDurationClampsAndRoundTrips)
{
    auto device = CreateHeadlessMetalDevice();
    if (!device)
        GTEST_SKIP() << "Metal backend unavailable";

    EXPECT_DOUBLE_EQ(device->GetPresentMinDurationSeconds(), 0.0);
    device->SetPresentMinDurationSeconds(1.0 / 120.0);
    EXPECT_DOUBLE_EQ(device->GetPresentMinDurationSeconds(), 1.0 / 120.0);
    device->SetPresentMinDurationSeconds(-0.5);
    EXPECT_DOUBLE_EQ(device->GetPresentMinDurationSeconds(), 0.0);
    device->SetPresentMinDurationSeconds(std::numeric_limits<double>::quiet_NaN());
    EXPECT_DOUBLE_EQ(device->GetPresentMinDurationSeconds(), 0.0);
    device->SetPresentMinDurationSeconds(std::numeric_limits<double>::infinity());
    EXPECT_DOUBLE_EQ(device->GetPresentMinDurationSeconds(), 0.0);

    device->Shutdown();
}

TEST(MetalSwapchainPolicy, SteamOverlayCompatibilityOverridesFramebufferOnly)
{
    EXPECT_FALSE(MetalSwapchain::ResolveFramebufferOnly(false, false, false));
    EXPECT_TRUE(MetalSwapchain::ResolveFramebufferOnly(false, true, false));
    EXPECT_TRUE(MetalSwapchain::ResolveFramebufferOnly(true, false, false));
    EXPECT_FALSE(MetalSwapchain::ResolveFramebufferOnly(false, true, true));
    EXPECT_FALSE(MetalSwapchain::ResolveFramebufferOnly(true, true, true));
}

TEST(Metal4TextureViewPool, ContiguousResourceIdsAndCopyWorkOnHardware)
{
    const GameEngine::Rendering::Tests::ScopedEnvVar metal4Mode("GE_METAL_DISABLE_METAL4", "0");
    auto device = CreateHeadlessMetalDevice();
    if (!device)
        GTEST_SKIP() << "Metal backend unavailable";
    auto* metalDevice = dynamic_cast<MetalDevice*>(device.get());
    ASSERT_NE(metalDevice, nullptr);
    if (!metalDevice->UsesMetal4())
        GTEST_SKIP() << "Requires Metal 4 command path";

    Metal4Context* context = metalDevice->GetMetal4Context();
    ASSERT_NE(context, nullptr);
    Metal4TextureViewPool* pool = context->GetTextureViewPool();
    ASSERT_NE(pool, nullptr);
    ASSERT_TRUE(pool->IsValid());
    const uint64_t baseId = pool->BaseResourceID();
    ASSERT_NE(baseId, 0u);

    TextureDesc td{};
    td.width = 16;
    td.height = 16;
    td.mipLevels = 1;
    td.arrayLayers = 1;
    td.sampleCount = 1;
    td.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    td.usage = static_cast<uint32_t>(TextureUsage::ShaderResource);
    const TextureHandle texA = device->CreateTexture(td);
    const TextureHandle texB = device->CreateTexture(td);
    ASSERT_TRUE(texA.IsValid());
    ASSERT_TRUE(texB.IsValid());
    const MetalTexture* recA = metalDevice->GetMetalTexture(texA);
    const MetalTexture* recB = metalDevice->GetMetalTexture(texB);
    ASSERT_NE(recA, nullptr);
    ASSERT_NE(recB, nullptr);
    MTL::Texture* mtlA = recA->texture;
    MTL::Texture* mtlB = recB->texture;
    ASSERT_NE(mtlA, nullptr);
    ASSERT_NE(mtlB, nullptr);

    const uint64_t slot3 = pool->SetTextureView(3, mtlA);
    const uint64_t slot7 = pool->SetTextureView(7, mtlB);
    EXPECT_EQ(slot3, baseId + 3);
    EXPECT_EQ(slot7, baseId + 7);
    EXPECT_EQ(pool->SetTextureView(pool->Capacity(), mtlA), 0u);

    Metal4TextureViewPool dstPool;
    ASSERT_TRUE(dstPool.Initialize(metalDevice->GetMTLDevice(), 8, "Test.Metal4.CopyPool"));
    EXPECT_TRUE(dstPool.CopyViewsFrom(*pool, 3, 2, 1));
    EXPECT_FALSE(dstPool.CopyViewsFrom(*pool, pool->Capacity() - 1, 4, 0));
    EXPECT_FALSE(dstPool.CopyViewsFrom(*pool, 3, 8, 2));
    dstPool.Shutdown();

    device->DestroyTexture(texB);
    device->DestroyTexture(texA);
    device->Shutdown();
}

TEST(MetalResources, HardwareDescriptionMatchesActiveMetalVersion)
{
    for (const bool disableMetal4 : {false, true})
    {
        const GameEngine::Rendering::Tests::ScopedEnvVar metalMode("GE_METAL_DISABLE_METAL4",
                                                                   disableMetal4 ? "1" : "0");
        auto device = CreateHeadlessMetalDevice();
        if (!device)
            GTEST_SKIP() << "Metal backend unavailable";

        const auto* metalDevice = dynamic_cast<const MetalDevice*>(device.get());
        ASSERT_NE(metalDevice, nullptr);

        const std::string description = device->GetHardwareDescription();
        const std::string expectedSuffix = metalDevice->UsesMetal4() ? "  Metal 4" : "  Metal 3";
        EXPECT_TRUE(description.ends_with(expectedSuffix))
            << "Hardware description '" << description << "' did not end with '" << expectedSuffix << "'";
        if (disableMetal4)
            EXPECT_FALSE(metalDevice->UsesMetal4());

        device->Shutdown();
    }
}
