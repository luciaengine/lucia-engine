#if defined(RENDERING_HAS_VULKAN)
#include "Engine/Rendering/Pipeline/DeviceTemporalUpscale.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Engine/Rendering/ClusterLOD/ClusterLODVisPipelineFeature.h"
#include "Engine/Rendering/HairStrandComponent.h"
#include "Engine/Rendering/Pipeline/Nodes/EngineNodeTypes.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "HeldPipelineBuilds.h"
#include "Rendering/Passes/TemporalAAOptions.h"
#include "TestCameraEye.h"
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

TEST(DeviceTemporalUpscaleTests, DlssPerfQualityAndDenoisedDescriptorValidation)
{
    EXPECT_EQ(VulkanDlss::SelectPerfQuality(1920u, 1080u, 1920u, 1080u), DlssPerfQuality::Dlaa);
    EXPECT_EQ(VulkanDlss::SelectPerfQuality(1280u, 720u, 1920u, 1080u), DlssPerfQuality::MaxQuality);
    EXPECT_EQ(VulkanDlss::SelectPerfQuality(1114u, 626u, 1920u, 1080u), DlssPerfQuality::Balanced);
    EXPECT_EQ(VulkanDlss::SelectPerfQuality(960u, 540u, 1920u, 1080u), DlssPerfQuality::MaxPerf);
    EXPECT_EQ(VulkanDlss::SelectPerfQuality(640u, 360u, 1920u, 1080u), DlssPerfQuality::UltraPerformance);
    EXPECT_EQ(VulkanDlss::SelectPerfQuality(0u, 0u, 0u, 0u), DlssPerfQuality::UltraPerformance);

    TemporalDenoisedUpscalerDesc desc{};
    desc.InputWidth = 1280u;
    desc.InputHeight = 720u;
    desc.OutputWidth = 1920u;
    desc.OutputHeight = 1080u;
    desc.DepthFormat = TextureFormat::R32_FLOAT;
    EXPECT_TRUE(VulkanDlss::ValidateDenoisedDesc(desc));

    desc.DepthFormat = TextureFormat::D32_FLOAT;
    EXPECT_TRUE(VulkanDlss::ValidateDenoisedDesc(desc));

    desc.DepthFormat = TextureFormat::R16_FLOAT;
    EXPECT_FALSE(VulkanDlss::ValidateDenoisedDesc(desc));
    desc.DepthFormat = TextureFormat::R32_FLOAT;

    desc.InputWidth = 2000u;
    EXPECT_FALSE(VulkanDlss::ValidateDenoisedDesc(desc));
    desc.InputWidth = 1280u;

    desc.RoughnessFormat = TextureFormat::R8_UNORM;
    EXPECT_FALSE(VulkanDlss::ValidateDenoisedDesc(desc));
    desc.RoughnessFormat = TextureFormat::R16_FLOAT;

    desc.OutputFormat = TextureFormat::RGBA8_UNORM;
    EXPECT_FALSE(VulkanDlss::ValidateDenoisedDesc(desc));
}

TEST(DeviceTemporalUpscaleTests, VulkanDenoisedUpscalerReturnsNullOnNonNvidiaHardware)
{
    auto* device = SharedHeadlessDevice();
    if (!device || device->GetCapabilities().vendor == GpuVendor::Nvidia)
        GTEST_SKIP() << "requires a non-NVIDIA Vulkan device";
    TemporalDenoisedUpscalerDesc desc{};
    desc.InputWidth = 640u;
    desc.InputHeight = 360u;
    desc.OutputWidth = 1280u;
    desc.OutputHeight = 720u;
    desc.DepthFormat = TextureFormat::R32_FLOAT;
    EXPECT_EQ(device->CreateTemporalDenoisedUpscaler(desc), nullptr);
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

namespace
{
class ScopedTsrOption
{
  public:
    explicit ScopedTsrOption(bool enabled) : m_Previous(Passes::IsTemporalSuperResolutionEnabled())
    {
        Passes::SetTemporalSuperResolutionEnabled(enabled);
    }
    ~ScopedTsrOption() { Passes::SetTemporalSuperResolutionEnabled(m_Previous); }
    ScopedTsrOption(const ScopedTsrOption&) = delete;
    ScopedTsrOption& operator=(const ScopedTsrOption&) = delete;

  private:
    bool m_Previous = false;
};

void VerifyTemporalAANodeTaauPrewarm(bool tsrEnabled)
{
    ScopedTsrOption tsrScope(tsrEnabled);
    DeviceWithFailingUpscaler device;
    DeviceDesc deviceDesc{};
    deviceDesc.enableSwapchain = false;
    deviceDesc.enableDebugLayer = false;
    deviceDesc.enableDynamicRendering = true;
    if (!device.Initialize(deviceDesc))
        GTEST_SKIP() << "requires a Vulkan device";

    {
        RenderServices rs;
        ASSERT_TRUE(rs.Initialize(&device));

        const CameraId camId = rs.Views().AllocateCamera("TaaPrewarmCam");
        const ViewId viewId = rs.Views().AllocateView("TaaPrewarmView", camId, ViewPurpose::Game);
        rs.Views().SetViewWorldPaused(viewId, false);
        rs.Views().SetViewAntiAliasing(viewId, true, AntiAliasingMode::TAA, 8u);
        rs.Views().SetViewRenderScale(viewId, 0.5f);

        CameraData camera{};
        camera.view = Mathematics::Matrix4x4::Identity();
        camera.proj = Mathematics::Matrix4x4::PerspectiveReverseZ(1.0471976f, 1.0f, 0.1f, 500.0f);
        camera.viewProj = camera.proj * camera.view;
        rs.Views().SetCameraData(camId, ::GameEngine::Tests::TestCameraWithEye(camera), {0.1f, 500.0f});

        RenderPipelineNodeRegistry registry;
        Nodes::RegisterEngineNodeTypes(registry);
        RenderPipelineBlueprint bp;
        bp.pipelineName = "TaaTaauPrewarmTest";
        bp.worldColorResolveTargetRef = "SceneColor";
        bp.resources.push_back(
            {"SceneColor",
             R"({"kind":"texture","scope":"perView","format":"R16G16B16A16_FLOAT","extent":{"scale":[1,1]},"usage":["renderTarget","shaderResource","unorderedAccess"]})"});
        bp.resources.push_back(
            {"ExposureHistory",
             R"({"kind":"buffer","scope":"perView","memoryUsage":"deviceLocal","usage":["storage"],"size":{"bytes":16},"zeroOnCreate":true})"});
        bp.resources.push_back(
            {"HDRTaa",
             R"({"kind":"texture","scope":"perView","format":"R16G16B16A16_FLOAT","extent":{"scale":[1,1]},"usage":["renderTarget","shaderResource","unorderedAccess"]})"});
        bp.passes.push_back(
            {"DepthResolve", "DepthResolve", true, true, R"({"id":"DepthResolve","type":"DepthResolve"})"});
        bp.passes.push_back(
            {"Taa", "TemporalAA", true, true, R"({"id":"Taa","type":"TemporalAA","input":"SceneColor","output":"HDRTaa"})"});
        bp.outputs.push_back({"FinalColor", "View.Resolve"});

        RenderPipelineInstance instance(rs, registry);
        instance.SetBlueprint(bp);

        Testing::HeldPipelineBuilds held(device, Testing::HeldPipelineBuilds::BlockingBuilds::RunAndCount);
        RenderGraph::RGResourcePool persistent(&device);
        RenderGraph::RGTransientPool transient(&device);
        RenderGraph::RGUploadRing ring(&device, 3, 65536);
        RenderGraph::RGFrame frame(&device, &persistent, &transient, &ring);
        frame.BeginFrame(0u);

        TextureDesc colorDesc{};
        colorDesc.width = 16u;
        colorDesc.height = 16u;
        colorDesc.depth = 1u;
        colorDesc.mipLevels = 1u;
        colorDesc.arrayLayers = 1u;
        colorDesc.sampleCount = 1u;
        colorDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
        colorDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource |
                                                TextureUsage::UnorderedAccess);
        colorDesc.persistent = true;
        colorDesc.debugName = "TaaPre.Color";
        const RenderGraph::RGTexture color = frame.ImportPersistentTexture("TaaPre.Color", colorDesc);

        TextureDesc depthDesc = colorDesc;
        depthDesc.format = static_cast<uint32_t>(TextureFormat::D32_FLOAT);
        depthDesc.usage = static_cast<uint32_t>(TextureUsage::DepthStencil | TextureUsage::ShaderResource);
        depthDesc.debugName = "TaaPre.Depth";
        const RenderGraph::RGTexture depth = frame.ImportPersistentTexture("TaaPre.Depth", depthDesc);

        rs.BeginWorldDrawFrame();
        rs.BuildWorldBatchKeys();
        const std::vector<Pipeline::ViewTargetsRG> targets = {Pipeline::ViewTargetsRG{viewId, color, depth, {}}};
        const std::vector<ViewDesc> views(rs.Views().GetViews().begin(), rs.Views().GetViews().end());
        (void)held.TakeBlockingCount();
        instance.Declare(frame, targets, views);
        const size_t scheduled = held.RunAll();
        frame.MarkOutput(color);
        frame.Execute();
        device.WaitForIdle();

        const std::set<std::string> warm = Testing::HeldPipelineBuilds::WarmComputePipelineNames(device);
        EXPECT_GE(scheduled, tsrEnabled ? 3u : 4u);
        EXPECT_TRUE(warm.contains("TAAResolveUpscale"));
        if (tsrEnabled)
        {
            EXPECT_TRUE(warm.contains("TSR_Resolve"));
            EXPECT_TRUE(warm.contains("TSR_RCAS"));
        }
        else
        {
            EXPECT_TRUE(warm.contains("TemporalUpscalePrepare"));
            EXPECT_TRUE(warm.contains("TemporalUpscaleRestore"));
        }
        EXPECT_EQ(held.TakeBlockingCount(), 0u);
        rs.Shutdown();
    }
    device.Shutdown();
}
} // namespace

TEST(DeviceTemporalUpscaleTests, TemporalAANodePrewarmsDeviceUpscalePipelinesForTaauWithoutBlocking)
{
    VerifyTemporalAANodeTaauPrewarm(false);
}

TEST(DeviceTemporalUpscaleTests, TemporalAANodePrewarmsTemporalSuperResolutionPipelinesWhenEnabledWithoutBlocking)
{
    VerifyTemporalAANodeTaauPrewarm(true);
}

TEST(DeviceTemporalUpscaleTests, HairRenderNodePrewarmsFirstFrameWithEcsHairStrandGroomWithoutBlocking)
{
    VulkanDevice device;
    DeviceDesc deviceDesc{};
    deviceDesc.enableSwapchain = false;
    deviceDesc.enableDebugLayer = false;
    deviceDesc.enableDynamicRendering = true;
    if (!device.Initialize(deviceDesc))
        GTEST_SKIP() << "requires a Vulkan device";

    {
        ECS::World world;
        RenderServices rs;
        ASSERT_TRUE(rs.Initialize(&device));

        const CameraId camId = rs.Views().AllocateCamera("HairPrewarmCam");
        const ViewId viewId = rs.Views().AllocateView("HairPrewarmView", camId, ViewPurpose::Game);
        rs.Views().SetViewWorldId(viewId, world.GetWorldId());
        rs.Views().SetViewWorldPaused(viewId, false);
        rs.Views().SetViewRenderLayerMask(viewId, RenderLayerMask::Default());

        CameraData camera{};
        camera.view = Mathematics::Matrix4x4::Identity();
        camera.proj = Mathematics::Matrix4x4::PerspectiveReverseZ(1.0471976f, 1.0f, 0.1f, 500.0f);
        camera.viewProj = camera.proj * camera.view;
        rs.Views().SetCameraData(camId, ::GameEngine::Tests::TestCameraWithEye(camera), {0.1f, 500.0f});

        RenderPipelineNodeRegistry registry;
        Nodes::RegisterEngineNodeTypes(registry);
        RenderPipelineBlueprint bp;
        bp.pipelineName = "HairPrewarmTest";
        bp.resources.push_back(
            {"HDRHair",
             R"({"kind":"texture","scope":"perView","format":"R16G16B16A16_FLOAT","extent":{"scale":[1,1]},"usage":["renderTarget","shaderResource","unorderedAccess"]})"});
        bp.passes.push_back(
            {"DepthResolve", "DepthResolve", true, true, R"({"id":"DepthResolve","type":"DepthResolve"})"});
        bp.passes.push_back(
            {"Hair", "HairRender", true, true, R"({"id":"Hair","type":"HairRender","input":"View.Color","output":"HDRHair"})"});
        bp.outputs.push_back({"FinalColor", "View.Resolve"});

        RenderPipelineInstance instance(rs, registry);
        instance.SetBlueprint(bp);

        Testing::HeldPipelineBuilds held(device, Testing::HeldPipelineBuilds::BlockingBuilds::RunAndCount);
        RenderGraph::RGResourcePool persistent(&device);
        RenderGraph::RGTransientPool transient(&device);
        RenderGraph::RGUploadRing ring(&device, 3, 65536);
        RenderGraph::RGFrame frame(&device, &persistent, &transient, &ring);

        TextureDesc colorDesc{};
        colorDesc.width = 16u;
        colorDesc.height = 16u;
        colorDesc.depth = 1u;
        colorDesc.mipLevels = 1u;
        colorDesc.arrayLayers = 1u;
        colorDesc.sampleCount = 1u;
        colorDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
        colorDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource |
                                                TextureUsage::UnorderedAccess);
        colorDesc.persistent = true;
        colorDesc.debugName = "HairPre.Color";

        TextureDesc depthDesc = colorDesc;
        depthDesc.format = static_cast<uint32_t>(TextureFormat::D32_FLOAT);
        depthDesc.usage = static_cast<uint32_t>(TextureUsage::DepthStencil | TextureUsage::ShaderResource);
        depthDesc.debugName = "HairPre.Depth";

        auto runFrame = [&](uint64_t frameIdx) -> size_t
        {
            frame.BeginFrame(frameIdx);
            const RenderGraph::RGTexture color = frame.ImportPersistentTexture("HairPre.Color", colorDesc);
            const RenderGraph::RGTexture depth = frame.ImportPersistentTexture("HairPre.Depth", depthDesc);
            rs.BeginWorldDrawFrame();
            rs.BuildWorldBatchKeys();
            const std::vector<Pipeline::ViewTargetsRG> targets = {Pipeline::ViewTargetsRG{viewId, color, depth, {}}};
            const std::vector<ViewDesc> views(rs.Views().GetViews().begin(), rs.Views().GetViews().end());
            (void)held.TakeBlockingCount();
            instance.Declare(frame, targets, views);
            const size_t scheduled = held.RunAll();
            frame.MarkOutput(color);
            frame.Execute();
            device.WaitForIdle();
            return scheduled;
        };

        // Frame 0 with no ECS groom only warms DepthResolve, never Hair shaders.
        (void)runFrame(0u);
        const std::set<std::string> warmEmpty = Testing::HeldPipelineBuilds::WarmComputePipelineNames(device);
        EXPECT_FALSE(warmEmpty.contains("NextGen_HairSimulate"));
        EXPECT_FALSE(warmEmpty.contains("NextGen_HairShade"));
        EXPECT_EQ(held.TakeBlockingCount(), 0u);

        // Spawn an ECS HairStrandGroom before the very first frame sees hair.
        const ECS::EntityHandle hairEntity = world.CreateEntity();
        Components::WorldTransform xf{};
        xf.Basis = Mathematics::Matrix3x3::Identity();
        world.AddComponent(hairEntity, xf);
        Components::HairStrandGroom groom{};
        groom.Enabled = true;
        groom.StrandCount = 4u;
        groom.VerticesPerStrand = 4u;
        world.AddComponent(hairEntity, groom);
        world.ProcessCommands();

        const size_t scheduledWithGroom = runFrame(1u);
        const std::set<std::string> warmWithGroom = Testing::HeldPipelineBuilds::WarmComputePipelineNames(device);
        EXPECT_GE(scheduledWithGroom, 2u);
        EXPECT_TRUE(warmWithGroom.contains("NextGen_HairSimulate"));
        EXPECT_TRUE(warmWithGroom.contains("NextGen_HairShade"));
        EXPECT_EQ(held.TakeBlockingCount(), 0u);
        rs.Shutdown();
    }
    device.Shutdown();
}

TEST(DeviceTemporalUpscaleTests, ClusterLODVisPipelineFeaturePrewarmsComputeAndOptionalMeshPipelineWithoutBlocking)
{
    VulkanDevice device;
    DeviceDesc deviceDesc{};
    deviceDesc.enableSwapchain = false;
    deviceDesc.enableDebugLayer = false;
    deviceDesc.enableDynamicRendering = true;
    if (!device.Initialize(deviceDesc))
        GTEST_SKIP() << "requires a Vulkan device";

    {
        ClusterLODVisPipelineFeature feature;
        Testing::HeldPipelineBuilds held(device, Testing::HeldPipelineBuilds::BlockingBuilds::RunAndCount);
        feature.RequestPipelinesAhead(device);
        const size_t scheduled = held.RunAll();
        const std::set<std::string> warm = Testing::HeldPipelineBuilds::WarmComputePipelineNames(device);
        EXPECT_GE(scheduled, 6u);
        EXPECT_TRUE(warm.contains("ClusterLOD_Cull"));
        EXPECT_TRUE(warm.contains("ClusterLOD_RasterSW"));
        EXPECT_TRUE(warm.contains("ClusterLOD_RasterHW"));
        EXPECT_TRUE(warm.contains("ClusterLOD_MergeHwVis"));
        EXPECT_TRUE(warm.contains("ClusterLOD_HzbOcclusionP2"));
        EXPECT_TRUE(warm.contains("ClusterLOD_Composite"));
        if (device.GetCapabilities().supportsMeshShaders)
        {
            PipelineFormatKey meshKey{};
            meshKey.ColorFormats[0] = TextureFormat::R32G32_UINT;
            meshKey.ColorCount = 1u;
            meshKey.DepthFormat = TextureFormat::D32_FLOAT;
            meshKey.RasterizationSamples = 1u;
            bool foundWarmMesh = false;
            for (uint32_t value = 1u; value <= 4096u; ++value)
            {
                const GraphicsPipelineId id{value};
                const GraphicsPipelineDesc* desc = device.LookupGraphicsPipeline(id);
                if (desc && desc->DebugName == "ClusterLOD_MeshRasterHW" &&
                    device.TryGetWarmGraphicsPipeline(id, meshKey).IsValid())
                {
                    foundWarmMesh = true;
                    break;
                }
            }
            EXPECT_TRUE(foundWarmMesh);
        }
        EXPECT_EQ(held.TakeBlockingCount(), 0u);
    }
    device.Shutdown();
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
