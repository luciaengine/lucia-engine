#if defined(RENDERING_HAS_VULKAN)
#include "Engine/Rendering/Pipeline/DeviceTemporalUpscale.h"
#include "HeldPipelineBuilds.h"
#include "VulkanQueue/TemporalFeatureLifetime.h"
#include "Engine/Rendering/RenderServices.h"
#include "Rendering/Core/CommandList.h"
#include "SharedHeadlessDevice.h"
#include "VulkanDevice/VulkanDevice.h"
#include "DLSS/VulkanDlss.h"
#include <gtest/gtest.h>

namespace
{
using namespace GameEngine;
using namespace Rendering;
using namespace Engine::Renderer;
using namespace Engine::Renderer::Pipeline;

class FailingUpscaler final : public ITemporalUpscaler
{
  public:
    FailingUpscaler(const TemporalUpscalerDesc& desc, unsigned& calls) : m_Desc(desc), m_Calls(calls) {}
    const TemporalUpscalerDesc& GetDesc() const override { return m_Desc; }
    bool Encode(CommandList&, const TemporalUpscalerFrame& frame) override
    {
        ++m_Calls;
        EXPECT_TRUE(frame.Reset);
        EXPECT_TRUE(frame.Exposure.IsValid());
        EXPECT_FLOAT_EQ(frame.MotionScaleX, -8.f);
        EXPECT_FLOAT_EQ(frame.MotionScaleY, -8.f);
        return false;
    }

  private:
    TemporalUpscalerDesc m_Desc;
    unsigned& m_Calls;
};

class DeviceWithFailingUpscaler final : public VulkanDevice
{
  public:
    unsigned Requests = 0;
    unsigned Encodes = 0;
    std::unique_ptr<ITemporalUpscaler> CreateTemporalUpscaler(const TemporalUpscalerDesc& desc) override
    {
        ++Requests;
        return std::make_unique<FailingUpscaler>(desc, Encodes);
    }
};

TEST(DeviceTemporalUpscaleTests, OnlyEligibleNvidiaDevicesQueryTheBackend)
{
    unsigned queries = 0;
    bool supported = true;
    const auto query = [&queries, &supported] { ++queries; return supported; };
    EXPECT_FALSE(VulkanDlss::EnableDeviceExtensions(GpuVendor::Amd, true, query));
    EXPECT_FALSE(VulkanDlss::EnableDeviceExtensions(GpuVendor::Nvidia, false, query));
    EXPECT_EQ(queries, 0u);
    EXPECT_TRUE(VulkanDlss::EnableDeviceExtensions(GpuVendor::Nvidia, true, query));
    supported = false;
    EXPECT_FALSE(VulkanDlss::EnableDeviceExtensions(GpuVendor::Nvidia, true, query));
    EXPECT_EQ(queries, 2u);
}

TEST(DeviceTemporalUpscaleTests, DetachedFeatureOutlivesItsLastInFlightSubmissions)
{
    TemporalFeatureLifetime lifetime;
    QueueTimelineProgress progress{};
    EXPECT_FALSE(lifetime.CanRetire(progress));
    progress.graphicsSubmitted = 4;
    progress.computeSubmitted = 7;
    lifetime.Detach();
    EXPECT_FALSE(lifetime.CanRetire(progress));
    progress.graphicsCompleted = 4;
    progress.computeCompleted = 6;
    EXPECT_FALSE(lifetime.CanRetire(progress));
    // Newer submissions on this device are independent of the detached view.
    progress.graphicsSubmitted = 5;
    progress.computeSubmitted = 8;
    progress.computeCompleted = 7;
    EXPECT_TRUE(lifetime.CanRetire(progress));
}

TEST(DeviceTemporalUpscaleTests, VulkanSelectsAProviderForEligibleHardware)
{
    auto* device = SharedHeadlessDevice();
    if (!device || device->GetCapabilities().vendor == GpuVendor::Nvidia)
        GTEST_SKIP() << "requires a non-NVIDIA Vulkan device";
    TemporalUpscalerDesc desc{};
    desc.InputWidth = desc.InputHeight = 32;
    desc.OutputWidth = desc.OutputHeight = 64;
#ifdef GE_TEST_NATIVE_FSR
    if (device->GetCapabilities().vendor == GpuVendor::Amd)
    {
        ASSERT_NE(device->CreateTemporalUpscaler(desc), nullptr);
        return;
    }
#endif
    EXPECT_EQ(device->CreateTemporalUpscaler(desc), nullptr);
}

void CheckRenderedScene(IDevice& device, DeviceTemporalUpscale& upscale, bool expectTemporalHistory)
{
    RenderServices services;
    ASSERT_TRUE(services.Initialize(&device));
    RenderGraph::RGResourcePool persistent(&device);
    RenderGraph::RGTransientPool transient(&device);
    RenderGraph::RGUploadRing ring(&device, 2, 65536);
    RenderGraph::RGFrame frame(&device, &persistent, &transient, &ring);
    ASSERT_TRUE(device.BeginFrame());
    frame.BeginFrame(1);

    TextureDesc texture{};
    texture.width = texture.height = 8;
    texture.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    texture.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::RenderTarget);
    DeviceTemporalUpscale::Inputs inputs{};
    inputs.Color = frame.CreateTexture("Test.Scene", texture);
    texture.format = static_cast<uint32_t>(TextureFormat::R16G16_FLOAT);
    inputs.Motion = frame.CreateTexture("Test.Motion", texture);
    texture.format = static_cast<uint32_t>(TextureFormat::D32_FLOAT);
    texture.usage = static_cast<uint32_t>(TextureUsage::DepthStencil | TextureUsage::ShaderResource);
    inputs.Depth = frame.CreateTexture("Test.Depth", texture);
    texture.width = texture.height = 16;
    texture.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    texture.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::TransferSrc);
    inputs.Output = frame.CreateTexture("Test.Display", texture);
    inputs.RenderWidth = inputs.RenderHeight = 8;
    inputs.OutputWidth = inputs.OutputHeight = 16;
    inputs.StationaryScene = true;
    inputs.CameraNearMeters = 0.1f;
    inputs.CameraFarMeters = 500.0f;
    inputs.FrameTimeMilliseconds = 16.0f;
    inputs.VerticalFovRadians = 1.0f;
    auto exposure = frame.AllocUpload<std::array<float, 4>>();
    ASSERT_TRUE(exposure.Valid());
    exposure.Ptr->fill(1.f);
    inputs.Exposure = {exposure.Buffer, exposure.Offset, 16, frame.ImportExternalBuffer("Test.Exposure", exposure.Buffer)};
    frame.AddPass("Test.Clear", 0, [&](RenderGraph::RGPassBuilder& pass)
    {
        RenderGraph::RGAttachmentOps clear{};
        clear.Load = RenderGraph::RGLoadOp::Clear;
        clear.Clear.Color.r = 2.f;
        clear.Clear.Color.g = 0.5f;
        pass.AttachColor(0, inputs.Color, clear);
        pass.AttachColor(1, inputs.Motion, clear);
        pass.AttachDepth(inputs.Depth, clear);
    }, [](RenderGraph::RGContext&){});

    ViewDesc view{};
    ViewDeclare declare(frame, view, services, "Test");
    ASSERT_TRUE(upscale.Declare(declare, inputs));
    const auto readback = device.CreateReadbackBuffer(16 * 16 * 8);
    frame.AddPass("Test.ReadDisplay", 0, [&](RenderGraph::RGPassBuilder& pass)
    {
        pass.Read(inputs.Output, RenderGraph::RGTextureRead::CopySrc);
        pass.PreventCulling();
    }, [output = inputs.Output, readback](RenderGraph::RGContext& ctx)
    {
        ctx.Cmd->CopyTextureSubresourceToBuffer(ctx.GetTexture(output), 0, 0, readback, 16, 16, 0, 0, 0, 0);
    });
    frame.Execute();
    device.FinalizeFrame();
    device.WaitForIdle();
    const auto* pixels = static_cast<const uint16_t*>(device.MapBuffer(readback));
    ASSERT_NE(pixels, nullptr);
    for (unsigned i = 0; i < 16 * 16; ++i)
    {
        // The FSR history is quantized. The spatial failure path copies this constant exactly.
        const int tolerance = expectTemporalHistory ? 8 : 0;
        ASSERT_NEAR(pixels[4 * i], 0x4000, tolerance);     // half-float 2
        ASSERT_NEAR(pixels[4 * i + 1], 0x3800, tolerance); // half-float 0.5
    }
    device.UnmapBuffer(readback);
    device.DestroyBuffer(readback);
    EXPECT_EQ(upscale.Declare(declare, inputs), expectTemporalHistory);
}

void CheckRenderedScene(IDevice& device, bool expectTemporalHistory)
{
    DeviceTemporalUpscale upscale;
    CheckRenderedScene(device, upscale, expectTemporalHistory);
}

TEST(DeviceTemporalUpscaleTests, RequestPipelinesAheadPrewarmsComputePipelinesWithoutBlocking)
{
    DeviceWithFailingUpscaler device;
    DeviceDesc deviceDesc{};
    deviceDesc.enableSwapchain = false;
    deviceDesc.enableDebugLayer = false;
    deviceDesc.enableDynamicRendering = true;
    if (!device.Initialize(deviceDesc))
        GTEST_SKIP() << "requires a Vulkan device";
    Testing::HeldPipelineBuilds held(device, Testing::HeldPipelineBuilds::BlockingBuilds::RunAndCount);
    DeviceTemporalUpscale upscale;
    upscale.RequestPipelinesAhead(device, 0u, true, true);
    const size_t scheduled = held.RunAll();
    const std::set<std::string> warm = Testing::HeldPipelineBuilds::WarmComputePipelineNames(device);
    EXPECT_GE(scheduled, 4u);
    EXPECT_TRUE(warm.contains("TemporalUpscalePrepare"));
    EXPECT_TRUE(warm.contains("TemporalUpscaleRestore"));
    EXPECT_TRUE(warm.contains("TemporalUpscalePrepareDepth"));
    EXPECT_TRUE(warm.contains("TemporalDenoisedGbufferUnpack"));
    EXPECT_EQ(held.TakeBlockingCount(), 0u);
    CheckRenderedScene(device, upscale, false);
    EXPECT_EQ(held.TakeBlockingCount(), 0u);
}

TEST(DeviceTemporalUpscaleTests, FailedEncodePresentsScenePixelsAndRefusesTheNextFrame)
{
    DeviceWithFailingUpscaler device;
    DeviceDesc deviceDesc{};
    deviceDesc.enableSwapchain = false;
    deviceDesc.enableDebugLayer = false;
    deviceDesc.enableDynamicRendering = true;
    if (!device.Initialize(deviceDesc))
        GTEST_SKIP() << "requires a Vulkan device";
    CheckRenderedScene(device, false);
    EXPECT_EQ(device.Requests, 1u);
    EXPECT_EQ(device.Encodes, 1u);
}
#ifdef GE_TEST_NATIVE_FSR
TEST(DeviceTemporalUpscaleTests, AmdFsrReconstructsHdrAndKeepsTheViewActive)
{
    auto* device = SharedHeadlessDevice();
    if (!device || device->GetCapabilities().vendor != GpuVendor::Amd)
        GTEST_SKIP() << "requires an AMD Vulkan device";
    CheckRenderedScene(*device, true);
}
#endif
} // namespace
#endif
