#include "Ocean/LakeRenderFeature.h"
#include "Ocean/OceanRenderNode.h"
#include "Ocean/ShallowWaterRenderFeature.h"
#include "Ocean/WaterRippleFeature.h"

#include "Engine/Rendering/Pipeline/Nodes/ViewParamsUploadNode.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ViewReadbackUtils.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGResourcePool.h"
#include "Rendering/Core/RenderGraph/RGTransientPool.h"
#include "Rendering/Core/RenderGraph/RGUploadRing.h"
#include "HeldPipelineBuilds.h"
#include "TestCameraEye.h"
#include "TestDeviceHelper.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/packing.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Ocean;

namespace
{
glm::mat4 MakeOrthoReverseZLH(float halfExtent, float nearZ, float farZ)
{
    glm::mat4 m(0.0f);
    m[0][0] = 1.0f / halfExtent;
    m[1][1] = 1.0f / halfExtent;
    m[2][2] = 1.0f / (nearZ - farZ);
    m[3][2] = farZ / (farZ - nearZ);
    m[3][3] = 1.0f;
    return m;
}
} // namespace

TEST(LakeFeatureGpuTests, SceneViewDefersLocalWaterUntilItsSurfacePipelinesAreWarm)
{
    using namespace Rendering;
    namespace P = Engine::Renderer::Pipeline;
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    Engine::Renderer::RenderServices services;
    ASSERT_TRUE(services.Initialize(device.get()));
    {
        constexpr uint64_t kWorld = 907u;
        auto& views = services.Views();
        const auto cameraId = views.AllocateCamera("LocalWaterCamera");
        CameraData camera{};
        camera.view = Mathematics::Matrix4x4::Identity();
        camera.proj = Mathematics::Matrix4x4(MakeOrthoReverseZLH(25.0f, 0.5f, 50.0f));
        camera.viewProj = camera.proj;
        camera.cameraPos.y = 12.0f;
        views.SetCameraData(cameraId, ::GameEngine::Tests::TestCameraWithEye(camera), {0.5f, 50.0f});
        const auto viewId = views.AllocateView("LocalWater", cameraId, ViewPurpose::EditorScene,
                                               ViewParticipation::OnDemand);
        views.SetViewWorldId(viewId, kWorld);
        views.SetViewRenderLayerMask(viewId, RenderLayerMask::Default());

        LakeSnapshot lake{};
        lake.EntityBits = 1u;
        lake.ScaledHalfExtents = {5.0f, 5.0f};
        lake.Surface.Shape = Components::LakeShape::Ellipse;
        lake.Surface.PlanarReflections = false;
        lake.Surface.UnderwaterTint = true;
        services.EnsureFeature<LakeRenderFeature>().SyncLakes(services, kWorld, {&lake, 1}, {});
        ShallowWaterSnapshot shallow{};
        shallow.EntityBits = 2u;
        shallow.ScaledHalfExtents = {5.0f, 5.0f};
        shallow.Settings.GridResolution = 65u;
        shallow.Settings.PlanarReflections = false;
        services.EnsureFeature<ShallowWaterRenderFeature>().SyncShallowWaters(
            services, kWorld, {&shallow, 1}, {}, {}, 1.0f / 60.0f);
        WaterRipplePoolSnapshot pool{};
        pool.EntityBits = 3u;
        pool.Desc.BoundsMinXZ = {-2.0f, -2.0f};
        pool.Desc.BoundsMaxXZ = {2.0f, 2.0f};
        pool.Desc.Width = pool.Desc.Height = 64u;
        services.EnsureFeature<WaterRippleFeature>().SyncPools(services, kWorld, {&pool, 1}, {}, 1.0f / 60.0f);

        P::RenderPipelineNodeRegistry registry;
        ASSERT_TRUE(registry.Register("ViewParamsUpload",
                                      [] { return std::make_unique<P::Nodes::ViewParamsUploadNode>(); }, true));
        ASSERT_TRUE(registry.Register("Ocean", [] { return std::make_unique<OceanRenderNode>(); }, true));
        P::RenderPipelineBlueprint blueprint;
        blueprint.pipelineName = "LocalWater";
        P::RenderPipelineBlueprint::Pass upload{};
        upload.id = "Params";
        upload.type = "ViewParamsUpload";
        upload.enabled = upload.perView = true;
        upload.passJson = R"({"buffer":"ViewParams"})";
        P::RenderPipelineBlueprint::Pass water{};
        water.id = "LocalWater";
        water.type = "Ocean";
        water.enabled = water.perView = true;
        water.passJson = R"({"mode":"underwater"})";
        blueprint.passes = {upload, water};
        P::RenderPipelineInstance pipeline(services, registry);
        pipeline.SetBlueprint(blueprint);

        RenderGraph::RGResourcePool persistent(device.get());
        RenderGraph::RGTransientPool transient(device.get());
        RenderGraph::RGUploadRing ring(device.get(), 2, 4 * 1024 * 1024);
        GameEngine::Testing::HeldPipelineBuilds held(*device);
        const auto declare = [&](uint64_t frameIndex, size_t expectedDraws)
        {
            RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);
            frame.BeginFrame(frameIndex);
            TextureDesc desc{};
            desc.width = desc.height = 64u;
            desc.depth = desc.mipLevels = desc.arrayLayers = desc.sampleCount = 1u;
            desc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
            desc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource);
            const auto color = frame.CreateTexture("LocalWaterColor", desc);
            desc.format = static_cast<uint32_t>(TextureFormat::D32_FLOAT);
            desc.usage = static_cast<uint32_t>(TextureUsage::DepthStencil | TextureUsage::ShaderResource);
            const auto depth = frame.CreateTexture("LocalWaterDepth", desc);
            const P::ViewTargetsRG target{viewId, color, depth, {}};
            ViewDesc active = *views.FindViewDesc(viewId);
            active.participationFrames = 1;
            pipeline.Declare(frame, {&target, 1}, {&active, 1});
            size_t draws = 0;
            for (const auto& attachment : frame.Attachments())
                if (attachment.Tex == color.Id && attachment.Ops.Load == RenderGraph::RGLoadOp::Load)
                    ++draws;
            EXPECT_EQ(draws, expectedDraws);
            frame.DiscardRecordedPasses();
        };
        declare(0, 0);
        EXPECT_EQ(views.FindViewDesc(viewId)->participationFrames, 2u);
        EXPECT_GE(held.RunAll(), 3u);
        declare(1, 3);
        held.RunAll();

        // Going underwater requests the tint for the first time. The three warm surfaces keep drawing.
        camera.cameraPos.y = -1.0f;
        views.SetCameraData(cameraId, ::GameEngine::Tests::TestCameraWithEye(camera), {0.5f, 50.0f});
        declare(2, 3);
        EXPECT_GE(held.RunAll(), 1u);
        declare(3, 4);
        held.RunAll();
    }
    services.Shutdown();
    device->Shutdown();
}

TEST(LakeFeatureGpuTests, OceanRenderNodeDrawsStandaloneLakeWithoutOceanOnHeadlessGpu)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    Engine::Renderer::RenderServices services;
    ASSERT_TRUE(services.Initialize(device.get()));
    {
        using namespace Rendering;
        namespace P = Engine::Renderer::Pipeline;

        constexpr uint32_t kSize = 64u;
        constexpr uint64_t kWorldId = 321u;

        // Top-down orthographic camera covering [-25, +25] in X and Z.
        // The elliptical lake has HalfExtents (15, 12), so center pixels hit water
        // while corners remain untouched background black.
        const auto cameraId = services.Views().AllocateCamera("LakeTopDown");
        CameraData camera{};
        const glm::mat4 viewMat = glm::lookAtLH(glm::vec3(0.0f, 12.0f, 0.0f), glm::vec3(0.0f, 0.0f, 0.0f),
                                                glm::vec3(0.0f, 0.0f, 1.0f));
        const glm::mat4 projMat = MakeOrthoReverseZLH(25.0f, 0.5f, 50.0f);
        camera.view = Mathematics::Matrix4x4(viewMat);
        camera.proj = Mathematics::Matrix4x4(projMat);
        camera.viewProj = Mathematics::Matrix4x4(projMat * viewMat);
        camera.cameraPos = Mathematics::Vector4(0.0f, 12.0f, 0.0f, 1.0f);
        services.Views().SetCameraData(cameraId, ::GameEngine::Tests::TestCameraWithEye(camera), {0.5f, 50.0f});

        const auto viewId = services.Views().AllocateView("LakeTestView", cameraId);
        services.Views().SetViewWorldId(viewId, kWorldId);
        services.Views().SetViewRenderLayerMask(viewId, RenderLayerMask::Default());

        auto& lakeFeature = services.EnsureFeature<LakeRenderFeature>();
        LakeSnapshot snap{};
        snap.EntityBits = 99u;
        snap.Center = {0.0f, 0.0f, 0.0f};
        snap.ScaledHalfExtents = {15.0f, 12.0f};
        snap.Surface.Shape = Components::LakeShape::Ellipse;
        snap.Surface.GridDivisions = 48u;
        snap.Surface.PlanarReflections = false;

        LakeLightingState lighting{};
        lighting.SunDirToLight = {0.35f, 0.75f, 0.55f};
        lighting.SunColor = {2.5f, 2.4f, 2.2f};
        lighting.SkyHorizon = {0.6f, 0.72f, 0.85f};
        lighting.SkyZenith = {0.22f, 0.42f, 0.72f};
        lighting.TimeSeconds = 1.5f;

        const LakeSnapshot lakes[] = {snap};
        lakeFeature.SyncLakes(services, kWorldId, lakes, lighting);

        P::RenderPipelineNodeRegistry registry;
        ASSERT_TRUE(registry.Register("ViewParamsUpload",
                                      [] { return std::make_unique<P::Nodes::ViewParamsUploadNode>(); }, true));
        ASSERT_TRUE(registry.Register("Ocean", [] { return std::make_unique<OceanRenderNode>(); }, true));

        P::RenderPipelineBlueprint blueprint;
        blueprint.pipelineName = "LakeGpuTest";
        P::RenderPipelineBlueprint::Pass upload{};
        upload.id = "Params";
        upload.type = "ViewParamsUpload";
        upload.enabled = upload.perView = true;
        upload.passJson = R"({"buffer":"ViewParams"})";
        P::RenderPipelineBlueprint::Pass ocean{};
        ocean.id = "OceanUnderwater";
        ocean.type = "Ocean";
        ocean.enabled = ocean.perView = true;
        ocean.passJson = R"({"mode":"underwater"})";
        blueprint.passes = {upload, ocean};

        P::RenderPipelineInstance pipeline(services, registry);
        pipeline.SetBlueprint(blueprint);

        RenderGraph::RGResourcePool persistent(device.get());
        RenderGraph::RGTransientPool transient(device.get());
        RenderGraph::RGUploadRing ring(device.get(), 2, 1024 * 1024);
        RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);

        auto renderAndReadback = [&](uint64_t frameIndex, std::vector<glm::vec4>& outPixels)
        {
            frame.BeginFrame(frameIndex);
            TextureDesc colorDesc{};
            colorDesc.width = kSize;
            colorDesc.height = kSize;
            colorDesc.depth = colorDesc.mipLevels = colorDesc.arrayLayers = colorDesc.sampleCount = 1u;
            colorDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
            colorDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource |
                                                    TextureUsage::TransferSrc);
            const auto colorRg = frame.CreateTexture("LakeColor", colorDesc);

            TextureDesc depthDesc = colorDesc;
            depthDesc.format = static_cast<uint32_t>(TextureFormat::D32_FLOAT);
            depthDesc.usage = static_cast<uint32_t>(TextureUsage::DepthStencil | TextureUsage::ShaderResource);
            const auto depthRg = frame.CreateTexture("LakeDepth", depthDesc);

            frame.AddPass(
                "ClearTargets", PassPhase::kDefault,
                [colorRg, depthRg](RenderGraph::RGPassBuilder& p)
                {
                    p.AttachColor(0u, colorRg,
                                  {.Load = RenderGraph::RGLoadOp::Clear,
                                   .Store = RenderGraph::RGStoreOp::Store,
                                   .Clear = {.Color = {0.0f, 0.0f, 0.0f, 1.0f}}});
                    p.AttachDepth(depthRg,
                                  {.Load = RenderGraph::RGLoadOp::Clear,
                                   .Store = RenderGraph::RGStoreOp::Store,
                                   .Clear = {.Depth = 0.0f}},
                                  RenderGraph::RGDepthAccess::ReadWrite);
                },
                [](RenderGraph::RGContext&) {});

            std::vector<P::ViewTargetsRG> targets{{viewId, colorRg, depthRg, {}}};
            pipeline.Declare(frame, targets, services.Views().GetViews());

            auto ticket = RequestTextureReadbackRG(device.get(), frame, colorRg, "LakeReadback");
            ASSERT_NE(ticket, nullptr);

            frame.Execute();
            OnFrameSubmittedReadbacksRG(frame, frame.SubmissionToken());
            device->WaitForIdle();

            ViewReadbackResult readback{};
            ASSERT_TRUE(ticket->TryGet(readback));
            ASSERT_EQ(readback.width, kSize);
            ASSERT_EQ(readback.height, kSize);

            outPixels.resize(size_t(kSize) * size_t(kSize));
            for (uint32_t py = 0; py < kSize; ++py)
            {
                const uint8_t* row = readback.pixels.data() + size_t(py) * size_t(kSize) * 8u;
                for (uint32_t px = 0; px < kSize; ++px)
                {
                    uint16_t h[4] = {};
                    std::memcpy(h, row + size_t(px) * 8u, 8u);
                    outPixels[size_t(py) * kSize + px] = glm::vec4(
                        glm::unpackHalf1x16(h[0]), glm::unpackHalf1x16(h[1]), glm::unpackHalf1x16(h[2]),
                        glm::unpackHalf1x16(h[3]));
                }
            }
        };

        std::vector<glm::vec4> pixels;
        ASSERT_NO_FATAL_FAILURE(renderAndReadback(1u, pixels));

        const glm::vec4 corner = pixels[1u * kSize + 1u];
        EXPECT_LT(std::max({corner.r, corner.g, corner.b}), 0.01f)
            << "Corner outside elliptical LakeSurface should stay background black";

        const glm::vec4 center = pixels[(kSize / 2u) * kSize + (kSize / 2u)];
        EXPECT_FALSE(std::isnan(center.r) || std::isnan(center.g) || std::isnan(center.b));
        EXPECT_GT(std::max({center.r, center.g, center.b}), 0.02f)
            << "Standalone LakeSurface center should render visible water shading without OceanSurface";

        // Second frame with whirlpool enabled should perturb interior pixels and produce zero NaNs.
        snap.Surface.WhirlpoolEnabled = true;
        snap.Surface.WhirlpoolRadius = 3.0f;
        snap.Surface.WhirlpoolDepth = 2.0f;
        snap.Surface.WhirlpoolStrength = 1.2f;
        const LakeSnapshot whirlpoolLakes[] = {snap};
        lakeFeature.SyncLakes(services, kWorldId, whirlpoolLakes, lighting);

        std::vector<glm::vec4> vortexPixels;
        ASSERT_NO_FATAL_FAILURE(renderAndReadback(2u, vortexPixels));

        float maxDelta = 0.0f;
        for (uint32_t py = kSize / 4u; py < (kSize * 3u) / 4u; ++py)
        {
            for (uint32_t px = kSize / 4u; px < (kSize * 3u) / 4u; ++px)
            {
                const glm::vec4 a = pixels[size_t(py) * kSize + px];
                const glm::vec4 b = vortexPixels[size_t(py) * kSize + px];
                ASSERT_FALSE(std::isnan(b.r) || std::isnan(b.g) || std::isnan(b.b));
                maxDelta = std::max({maxDelta, std::abs(a.r - b.r), std::abs(a.g - b.g), std::abs(a.b - b.b)});
            }
        }
        EXPECT_GT(maxDelta, 0.02f) << "Enabling Whirlpool should visibly perturb the lake core shading";
    }
    services.Shutdown();
    device->Shutdown();
}

TEST(LakeFeatureGpuTests, ResolvesMsaa4xLakeIntoViewResolve)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    Engine::Renderer::RenderServices services;
    ASSERT_TRUE(services.Initialize(device.get()));
    {
        using namespace Rendering;
        namespace P = Engine::Renderer::Pipeline;

        constexpr uint32_t kSize = 64u;
        constexpr uint32_t kSamples = 4u;
        constexpr uint64_t kWorldId = 654u;

        const auto cameraId = services.Views().AllocateCamera("LakeMsaa4xTopDown");
        CameraData camera{};
        const glm::mat4 viewMat = glm::lookAtLH(glm::vec3(0.0f, 12.0f, 0.0f), glm::vec3(0.0f, 0.0f, 0.0f),
                                                glm::vec3(0.0f, 0.0f, 1.0f));
        const glm::mat4 projMat = MakeOrthoReverseZLH(25.0f, 0.5f, 50.0f);
        camera.view = Mathematics::Matrix4x4(viewMat);
        camera.proj = Mathematics::Matrix4x4(projMat);
        camera.viewProj = Mathematics::Matrix4x4(projMat * viewMat);
        camera.cameraPos = Mathematics::Vector4(0.0f, 12.0f, 0.0f, 1.0f);
        services.Views().SetCameraData(cameraId, ::GameEngine::Tests::TestCameraWithEye(camera), {0.5f, 50.0f});

        const auto viewId = services.Views().AllocateView("LakeMsaa4xView", cameraId);
        services.Views().SetViewWorldId(viewId, kWorldId);
        services.Views().SetViewRenderLayerMask(viewId, RenderLayerMask::Default());

        auto& lakeFeature = services.EnsureFeature<LakeRenderFeature>();
        LakeSnapshot snap{};
        snap.EntityBits = 101u;
        snap.Center = {0.0f, 0.0f, 0.0f};
        snap.ScaledHalfExtents = {15.0f, 12.0f};
        snap.Surface.Shape = Components::LakeShape::Ellipse;
        snap.Surface.GridDivisions = 48u;
        snap.Surface.PlanarReflections = false;

        LakeLightingState lighting{};
        lighting.SunDirToLight = {0.35f, 0.75f, 0.55f};
        lighting.SunColor = {2.5f, 2.4f, 2.2f};
        lighting.SkyHorizon = {0.6f, 0.72f, 0.85f};
        lighting.SkyZenith = {0.22f, 0.42f, 0.72f};
        lighting.TimeSeconds = 1.5f;

        const LakeSnapshot lakes[] = {snap};
        lakeFeature.SyncLakes(services, kWorldId, lakes, lighting);

        P::RenderPipelineNodeRegistry registry;
        ASSERT_TRUE(registry.Register("ViewParamsUpload",
                                      [] { return std::make_unique<P::Nodes::ViewParamsUploadNode>(); }, true));
        ASSERT_TRUE(registry.Register("Ocean", [] { return std::make_unique<OceanRenderNode>(); }, true));

        P::RenderPipelineBlueprint blueprint;
        blueprint.pipelineName = "LakeMsaa4xGpuTest";
        P::RenderPipelineBlueprint::Pass upload{};
        upload.id = "Params";
        upload.type = "ViewParamsUpload";
        upload.enabled = upload.perView = true;
        upload.passJson = R"({"buffer":"ViewParams"})";
        P::RenderPipelineBlueprint::Pass ocean{};
        ocean.id = "OceanUnderwater";
        ocean.type = "Ocean";
        ocean.enabled = ocean.perView = true;
        ocean.passJson = R"({"mode":"underwater"})";
        blueprint.passes = {upload, ocean};

        P::RenderPipelineInstance pipeline(services, registry);
        pipeline.SetBlueprint(blueprint);

        RenderGraph::RGResourcePool persistent(device.get());
        RenderGraph::RGTransientPool transient(device.get());
        RenderGraph::RGUploadRing ring(device.get(), 2, 1024 * 1024);
        RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);

        frame.BeginFrame(1u);
        TextureDesc msaaColorDesc{};
        msaaColorDesc.width = kSize;
        msaaColorDesc.height = kSize;
        msaaColorDesc.depth = msaaColorDesc.mipLevels = msaaColorDesc.arrayLayers = 1u;
        msaaColorDesc.sampleCount = kSamples;
        msaaColorDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
        msaaColorDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource);
        const auto msaaColorRg = frame.CreateTexture("LakeColor4x", msaaColorDesc);

        TextureDesc msaaDepthDesc = msaaColorDesc;
        msaaDepthDesc.format = static_cast<uint32_t>(TextureFormat::D32_FLOAT);
        msaaDepthDesc.usage = static_cast<uint32_t>(TextureUsage::DepthStencil | TextureUsage::ShaderResource);
        const auto msaaDepthRg = frame.CreateTexture("LakeDepth4x", msaaDepthDesc);

        TextureDesc resolveDesc = msaaColorDesc;
        resolveDesc.sampleCount = 1u;
        resolveDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource |
                                                  TextureUsage::TransferSrc);
        const auto resolveRg = frame.CreateTexture("LakeResolve1x", resolveDesc);

        frame.AddPass(
            "ClearMsaaTargets", PassPhase::kDefault,
            [msaaColorRg, msaaDepthRg](RenderGraph::RGPassBuilder& p)
            {
                p.AttachColor(0u, msaaColorRg,
                              {.Load = RenderGraph::RGLoadOp::Clear,
                               .Store = RenderGraph::RGStoreOp::Store,
                               .Clear = {.Color = {0.0f, 0.0f, 0.0f, 1.0f}}});
                p.AttachDepth(msaaDepthRg,
                              {.Load = RenderGraph::RGLoadOp::Clear,
                               .Store = RenderGraph::RGStoreOp::Store,
                               .Clear = {.Depth = 0.0f}},
                              RenderGraph::RGDepthAccess::ReadWrite);
            },
            [](RenderGraph::RGContext&) {});

        frame.AddPass(
            "ClearResolveTarget", PassPhase::kDefault,
            [resolveRg](RenderGraph::RGPassBuilder& p)
            {
                p.AttachColor(0u, resolveRg,
                              {.Load = RenderGraph::RGLoadOp::Clear,
                               .Store = RenderGraph::RGStoreOp::Store,
                               .Clear = {.Color = {0.0f, 0.0f, 0.0f, 1.0f}}});
            },
            [](RenderGraph::RGContext&) {});

        std::vector<P::ViewTargetsRG> targets{{viewId, msaaColorRg, msaaDepthRg, resolveRg}};
        pipeline.Declare(frame, targets, services.Views().GetViews());

        auto ticket = RequestTextureReadbackRG(device.get(), frame, resolveRg, "LakeMsaa4xResolveReadback");
        ASSERT_NE(ticket, nullptr);

        frame.Execute();
        OnFrameSubmittedReadbacksRG(frame, frame.SubmissionToken());
        device->WaitForIdle();

        ViewReadbackResult readback{};
        ASSERT_TRUE(ticket->TryGet(readback));
        ASSERT_EQ(readback.width, kSize);
        ASSERT_EQ(readback.height, kSize);

        auto unpackPixel = [&](uint32_t px, uint32_t py) -> glm::vec4
        {
            const uint8_t* ptr = readback.pixels.data() + (size_t(py) * kSize + px) * 8u;
            uint16_t h[4] = {};
            std::memcpy(h, ptr, 8u);
            return glm::vec4(glm::unpackHalf1x16(h[0]), glm::unpackHalf1x16(h[1]), glm::unpackHalf1x16(h[2]),
                             glm::unpackHalf1x16(h[3]));
        };

        const glm::vec4 corner = unpackPixel(1u, 1u);
        EXPECT_LT(std::max({corner.r, corner.g, corner.b}), 0.01f)
            << "Corner outside MSAA 4x lake should stay black in ViewResolve";

        const glm::vec4 center = unpackPixel(kSize / 2u, kSize / 2u);
        EXPECT_FALSE(std::isnan(center.r) || std::isnan(center.g) || std::isnan(center.b));
        EXPECT_GT(std::max({center.r, center.g, center.b}), 0.02f)
            << "MSAA 4x LakeSurface must resolve into ViewResolve so Tonemap displays the water";
    }
    services.Shutdown();
    device->Shutdown();
}

TEST(LakeFeatureGpuTests, LakeSurfacePerturbsFromOverlappingWaterRipplePoolOnHeadlessGpu)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    Engine::Renderer::RenderServices services;
    ASSERT_TRUE(services.Initialize(device.get()));
    {
        using namespace Rendering;
        namespace P = Engine::Renderer::Pipeline;

        constexpr uint32_t kSize = 64u;
        constexpr uint64_t kWorldId = 654u;

        const auto cameraId = services.Views().AllocateCamera("LakeRippleTopDown");
        CameraData camera{};
        const glm::mat4 viewMat = glm::lookAtLH(glm::vec3(0.0f, 8.0f, 0.0f), glm::vec3(0.0f, 0.0f, 0.0f),
                                                glm::vec3(0.0f, 0.0f, 1.0f));
        const glm::mat4 projMat = MakeOrthoReverseZLH(6.0f, 0.5f, 40.0f);
        camera.view = Mathematics::Matrix4x4(viewMat);
        camera.proj = Mathematics::Matrix4x4(projMat);
        camera.viewProj = Mathematics::Matrix4x4(projMat * viewMat);
        camera.cameraPos = Mathematics::Vector4(0.0f, 8.0f, 0.0f, 1.0f);
        services.Views().SetCameraData(cameraId, ::GameEngine::Tests::TestCameraWithEye(camera), {0.5f, 40.0f});

        const auto viewId = services.Views().AllocateView("LakeRippleView", cameraId);
        services.Views().SetViewWorldId(viewId, kWorldId);
        services.Views().SetViewRenderLayerMask(viewId, RenderLayerMask::Default());

        auto& lakeFeature = services.EnsureFeature<LakeRenderFeature>();
        LakeSnapshot lakeSnap{};
        lakeSnap.EntityBits = 77u;
        lakeSnap.Center = {0.0f, 0.0f, 0.0f};
        lakeSnap.ScaledHalfExtents = {10.0f, 10.0f};
        lakeSnap.Surface.Shape = Components::LakeShape::Rectangle;
        lakeSnap.Surface.GridDivisions = 48u;
        lakeSnap.Surface.WindSpeed = 0.05f;
        lakeSnap.Surface.SwellAmplitude = 0.0f;
        lakeSnap.Surface.RippleStrength = 0.05f;
        lakeSnap.Surface.PlanarReflections = false;

        LakeLightingState lighting{};
        lighting.SunDirToLight = {0.25f, 0.90f, 0.35f};
        lighting.SunColor = {4.0f, 3.8f, 3.5f};
        lighting.SkyHorizon = {0.65f, 0.78f, 0.92f};
        lighting.SkyZenith = {0.15f, 0.32f, 0.68f};
        lighting.TimeSeconds = 1.0f;
        const LakeSnapshot lakes[] = {lakeSnap};
        lakeFeature.SyncLakes(services, kWorldId, lakes, lighting);

        // Pair with a non-standalone WaterRipplePool overlapping the lake center so ONLY the
        // LakeSurface shader renders, perturbed by uRippleMap.
        auto& rippleFeature = services.EnsureFeature<WaterRippleFeature>();
        WaterRipplePoolSnapshot poolSnap{};
        poolSnap.EntityBits = 88u;
        poolSnap.Desc.BoundsMinXZ = {-4.0f, -4.0f};
        poolSnap.Desc.BoundsMaxXZ = {4.0f, 4.0f};
        poolSnap.Desc.Width = 64u;
        poolSnap.Desc.Height = 64u;
        poolSnap.Desc.MaxAmplitude = 0.25f;
        poolSnap.WaterY = 0.0f;
        poolSnap.NormalStrength = 6.0f;
        poolSnap.RenderStandaloneSurface = false;
        const WaterRipplePoolSnapshot pools[] = {poolSnap};
        rippleFeature.SyncPools(services, kWorldId, pools, {}, 1.0f / 60.0f);

        P::RenderPipelineNodeRegistry registry;
        ASSERT_TRUE(registry.Register("ViewParamsUpload",
                                      [] { return std::make_unique<P::Nodes::ViewParamsUploadNode>(); }, true));
        ASSERT_TRUE(registry.Register("Ocean", [] { return std::make_unique<OceanRenderNode>(); }, true));

        P::RenderPipelineBlueprint blueprint;
        blueprint.pipelineName = "LakeRippleCouplingTest";
        P::RenderPipelineBlueprint::Pass upload{};
        upload.id = "Params";
        upload.type = "ViewParamsUpload";
        upload.enabled = upload.perView = true;
        upload.passJson = R"({"buffer":"ViewParams"})";
        P::RenderPipelineBlueprint::Pass ocean{};
        ocean.id = "OceanUnderwater";
        ocean.type = "Ocean";
        ocean.enabled = ocean.perView = true;
        ocean.passJson = R"({"mode":"underwater"})";
        blueprint.passes = {upload, ocean};

        P::RenderPipelineInstance pipeline(services, registry);
        pipeline.SetBlueprint(blueprint);

        RenderGraph::RGResourcePool persistent(device.get());
        RenderGraph::RGTransientPool transient(device.get());
        RenderGraph::RGUploadRing ring(device.get(), 2, 1024 * 1024);
        RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);

        auto renderFrame = [&](uint64_t frameIdx, std::vector<glm::vec4>& outPixels) {
            frame.BeginFrame(frameIdx);
            TextureDesc colorDesc{};
            colorDesc.width = kSize;
            colorDesc.height = kSize;
            colorDesc.depth = colorDesc.mipLevels = colorDesc.arrayLayers = colorDesc.sampleCount = 1u;
            colorDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
            colorDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource |
                                                    TextureUsage::TransferSrc);
            const auto colorRg = frame.CreateTexture("LakeRippleColor", colorDesc);

            TextureDesc depthDesc = colorDesc;
            depthDesc.format = static_cast<uint32_t>(TextureFormat::D32_FLOAT);
            depthDesc.usage = static_cast<uint32_t>(TextureUsage::DepthStencil | TextureUsage::ShaderResource);
            const auto depthRg = frame.CreateTexture("LakeRippleDepth", depthDesc);

            frame.AddPass(
                "ClearTargets", PassPhase::kDefault,
                [colorRg, depthRg](RenderGraph::RGPassBuilder& p) {
                    p.AttachColor(0u, colorRg,
                                  {.Load = RenderGraph::RGLoadOp::Clear,
                                   .Store = RenderGraph::RGStoreOp::Store,
                                   .Clear = {.Color = {0.0f, 0.0f, 0.0f, 1.0f}}});
                    p.AttachDepth(depthRg,
                                  {.Load = RenderGraph::RGLoadOp::Clear,
                                   .Store = RenderGraph::RGStoreOp::Store,
                                   .Clear = {.Depth = 0.0f}},
                                  RenderGraph::RGDepthAccess::ReadWrite);
                },
                [](RenderGraph::RGContext&) {});

            std::vector<P::ViewTargetsRG> targets{{viewId, colorRg, depthRg, {}}};
            pipeline.Declare(frame, targets, services.Views().GetViews());

            auto ticket = RequestTextureReadbackRG(device.get(), frame, colorRg, "LakeRippleReadback");
            ASSERT_NE(ticket, nullptr);

            frame.Execute();
            OnFrameSubmittedReadbacksRG(frame, frame.SubmissionToken());
            device->WaitForIdle();

            ViewReadbackResult rb{};
            ASSERT_TRUE(ticket->TryGet(rb));
            outPixels.resize(size_t(kSize) * size_t(kSize));
            for (uint32_t py = 0; py < kSize; ++py)
            {
                const uint8_t* row = rb.pixels.data() + size_t(py) * size_t(kSize) * 8u;
                for (uint32_t px = 0; px < kSize; ++px)
                {
                    uint16_t h[4] = {};
                    std::memcpy(h, row + size_t(px) * 8u, 8u);
                    outPixels[size_t(py) * kSize + px] = glm::vec4(
                        glm::unpackHalf1x16(h[0]), glm::unpackHalf1x16(h[1]), glm::unpackHalf1x16(h[2]),
                        glm::unpackHalf1x16(h[3]));
                }
            }
        };

        std::vector<glm::vec4> calmPixels;
        ASSERT_NO_FATAL_FAILURE(renderFrame(1u, calmPixels));

        ASSERT_TRUE(rippleFeature.InjectSplash(kWorldId, 0.0f, 0.0f, 0.0f, 0.9f, 0.25f));
        for (int step = 0; step < 6; ++step)
            rippleFeature.SyncPools(services, kWorldId, pools, {}, 1.0f / 60.0f);

        std::vector<glm::vec4> rippledPixels;
        ASSERT_NO_FATAL_FAILURE(renderFrame(2u, rippledPixels));

        float maxDiff = 0.0f;
        uint32_t changedPixels = 0u;
        for (uint32_t py = 12u; py < kSize - 12u; ++py)
        {
            for (uint32_t px = 12u; px < kSize - 12u; ++px)
            {
                const glm::vec4 a = calmPixels[size_t(py) * kSize + px];
                const glm::vec4 b = rippledPixels[size_t(py) * kSize + px];
                const float d = std::max({std::abs(a.r - b.r), std::abs(a.g - b.g), std::abs(a.b - b.b)});
                maxDiff = std::max(maxDiff, d);
                if (d > 0.015f)
                    ++changedPixels;
            }
        }
        EXPECT_GT(maxDiff, 0.04f) << "WaterRipplePool splash should visibly perturb overlapping LakeSurface shading";
        EXPECT_GE(changedPixels, 12u) << "Rippling wavefront should affect multiple interior lake pixels";
    }
    services.Shutdown();
    device->Shutdown();
}

TEST(LakeFeatureGpuTests, DrawsSplineShapedLakeAndUnderwaterOverlayAndWaterRipplePoolOnHeadlessGpu)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    Engine::Renderer::RenderServices services;
    ASSERT_TRUE(services.Initialize(device.get()));
    {
        using namespace Rendering;
        namespace P = Engine::Renderer::Pipeline;

        constexpr uint32_t kSize = 64u;
        constexpr uint64_t kWorldId = 987u;

        // Top-down ortho camera covering [-25, +25] in X and Z (screen right = +X, screen up = +Z or -Z depending on lookAt up).
        const auto cameraId = services.Views().AllocateCamera("LakeSplineCam");
        CameraData camera{};
        const glm::mat4 viewMat = glm::lookAtLH(glm::vec3(0.0f, 12.0f, 0.0f), glm::vec3(0.0f, 0.0f, 0.0f),
                                                glm::vec3(0.0f, 0.0f, 1.0f));
        const glm::mat4 projMat = MakeOrthoReverseZLH(25.0f, 0.5f, 50.0f);
        camera.view = Mathematics::Matrix4x4(viewMat);
        camera.proj = Mathematics::Matrix4x4(projMat);
        camera.viewProj = Mathematics::Matrix4x4(projMat * viewMat);
        camera.cameraPos = Mathematics::Vector4(0.0f, 12.0f, 0.0f, 1.0f);
        services.Views().SetCameraData(cameraId, ::GameEngine::Tests::TestCameraWithEye(camera), {0.5f, 50.0f});

        const auto viewId = services.Views().AllocateView("LakeSplineView", cameraId);
        services.Views().SetViewWorldId(viewId, kWorldId);
        services.Views().SetViewRenderLayerMask(viewId, RenderLayerMask::Default());

        auto& lakeFeature = services.EnsureFeature<LakeRenderFeature>();
        auto& rippleFeature = services.EnsureFeature<WaterRippleFeature>();

        WaterRipplePoolSnapshot poolSnap{};
        poolSnap.EntityBits = 12u;
        poolSnap.Desc.BoundsMinXZ = {-20.0f, -20.0f};
        poolSnap.Desc.BoundsMaxXZ = {20.0f, 20.0f};
        poolSnap.Desc.Width = 64u;
        poolSnap.Desc.Height = 64u;
        poolSnap.Desc.MaxAmplitude = 0.25f;
        poolSnap.WaterY = 0.0f;
        const WaterRipplePoolSnapshot pools[] = {poolSnap};
        WaterRippleImpulse imp{};
        imp.FromX = -6.0f;
        imp.FromZ = -6.0f;
        imp.ToX = -6.0f;
        imp.ToZ = -6.0f;
        imp.WorldY = 0.0f;
        imp.RadiusMeters = 1.2f;
        imp.Strength = 0.22f;
        imp.IsTrail = false;
        const WaterRippleImpulse imps[] = {imp};
        rippleFeature.SyncPools(services, kWorldId, pools, imps, 0.016f);

        // Concave L-shape lake covering [-16, +16]^2 minus (+X, +Z) bay [0, +16]^2.
        LakeSnapshot snap{};
        snap.EntityBits = 200u;
        snap.Center = {0.0f, 0.0f, 0.0f};
        snap.ScaledHalfExtents = {17.0f, 17.0f};
        snap.Surface.Shape = Components::LakeShape::Spline;
        snap.Surface.GridDivisions = 48u;
        snap.Surface.PlanarReflections = false;
        snap.Surface.UnderwaterTint = true;
        snap.SplinePolygonLocalXZ = {
            {-16.0f, -16.0f}, {16.0f, -16.0f}, {16.0f, 0.0f},
            {0.0f, 0.0f},     {0.0f, 16.0f},   {-16.0f, 16.0f},
        };

        // Elevated second lake far off to the side to exercise multi-elevation snapshot handling.
        LakeSnapshot highSnap = snap;
        highSnap.EntityBits = 201u;
        highSnap.Center = {40.0f, 8.0f, 0.0f};
        highSnap.Surface.Shape = Components::LakeShape::Ellipse;
        highSnap.ScaledHalfExtents = {8.0f, 8.0f};
        highSnap.SplinePolygonLocalXZ.clear();

        LakeLightingState lighting{};
        lighting.SunDirToLight = {0.35f, 0.75f, 0.55f};
        lighting.SunColor = {2.5f, 2.4f, 2.2f};
        lighting.SkyHorizon = {0.6f, 0.72f, 0.85f};
        lighting.SkyZenith = {0.22f, 0.42f, 0.72f};
        lighting.TimeSeconds = 1.5f;

        const LakeSnapshot lakes[] = {snap, highSnap};
        lakeFeature.SyncLakes(services, kWorldId, lakes, lighting);

        P::RenderPipelineNodeRegistry registry;
        ASSERT_TRUE(registry.Register("ViewParamsUpload",
                                      [] { return std::make_unique<P::Nodes::ViewParamsUploadNode>(); }, true));
        ASSERT_TRUE(registry.Register("Ocean", [] { return std::make_unique<OceanRenderNode>(); }, true));

        P::RenderPipelineBlueprint blueprint;
        blueprint.pipelineName = "LakeSplineUnderwaterTest";
        P::RenderPipelineBlueprint::Pass upload{};
        upload.id = "Params";
        upload.type = "ViewParamsUpload";
        upload.enabled = upload.perView = true;
        upload.passJson = R"({"buffer":"ViewParams"})";
        P::RenderPipelineBlueprint::Pass ocean{};
        ocean.id = "OceanUnderwater";
        ocean.type = "Ocean";
        ocean.enabled = ocean.perView = true;
        ocean.passJson = R"({"mode":"underwater"})";
        blueprint.passes = {upload, ocean};

        P::RenderPipelineInstance pipeline(services, registry);
        pipeline.SetBlueprint(blueprint);

        RenderGraph::RGResourcePool persistent(device.get());
        RenderGraph::RGTransientPool transient(device.get());
        RenderGraph::RGUploadRing ring(device.get(), 2, 1024 * 1024);
        RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);

        auto renderAndReadback = [&](uint64_t frameIndex, std::vector<glm::vec4>& outPixels)
        {
            frame.BeginFrame(frameIndex);
            TextureDesc colorDesc{};
            colorDesc.width = kSize;
            colorDesc.height = kSize;
            colorDesc.depth = colorDesc.mipLevels = colorDesc.arrayLayers = colorDesc.sampleCount = 1u;
            colorDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
            colorDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource |
                                                    TextureUsage::TransferSrc);
            const auto colorRg = frame.CreateTexture("LakeSplineColor", colorDesc);

            TextureDesc depthDesc = colorDesc;
            depthDesc.format = static_cast<uint32_t>(TextureFormat::D32_FLOAT);
            depthDesc.usage = static_cast<uint32_t>(TextureUsage::DepthStencil | TextureUsage::ShaderResource);
            const auto depthRg = frame.CreateTexture("LakeSplineDepth", depthDesc);

            frame.AddPass(
                "ClearSplineTargets", PassPhase::kDefault,
                [colorRg, depthRg](RenderGraph::RGPassBuilder& p)
                {
                    p.AttachColor(0u, colorRg,
                                  {.Load = RenderGraph::RGLoadOp::Clear,
                                   .Store = RenderGraph::RGStoreOp::Store,
                                   .Clear = {.Color = {0.0f, 0.0f, 0.0f, 1.0f}}});
                    p.AttachDepth(depthRg,
                                  {.Load = RenderGraph::RGLoadOp::Clear,
                                   .Store = RenderGraph::RGStoreOp::Store,
                                   .Clear = {.Depth = 0.0f}},
                                  RenderGraph::RGDepthAccess::ReadWrite);
                },
                [](RenderGraph::RGContext&) {});

            std::vector<P::ViewTargetsRG> targets{{viewId, colorRg, depthRg, {}}};
            pipeline.Declare(frame, targets, services.Views().GetViews());

            auto ticket = RequestTextureReadbackRG(device.get(), frame, colorRg, "LakeSplineReadback");
            ASSERT_NE(ticket, nullptr);

            frame.Execute();
            OnFrameSubmittedReadbacksRG(frame, frame.SubmissionToken());
            device->WaitForIdle();

            ViewReadbackResult readback{};
            ASSERT_TRUE(ticket->TryGet(readback));
            outPixels.resize(size_t(kSize) * size_t(kSize));
            for (uint32_t py = 0; py < kSize; ++py)
            {
                const uint8_t* row = readback.pixels.data() + size_t(py) * size_t(kSize) * 8u;
                for (uint32_t px = 0; px < kSize; ++px)
                {
                    uint16_t h[4] = {};
                    std::memcpy(h, row + size_t(px) * 8u, 8u);
                    outPixels[size_t(py) * kSize + px] = glm::vec4(
                        glm::unpackHalf1x16(h[0]), glm::unpackHalf1x16(h[1]), glm::unpackHalf1x16(h[2]),
                        glm::unpackHalf1x16(h[3]));
                }
            }
        };

        std::vector<glm::vec4> abovePixels;
        ASSERT_NO_FATAL_FAILURE(renderAndReadback(1u, abovePixels));

        uint32_t litCount = 0u;
        uint32_t darkCount = 0u;
        for (const auto& p : abovePixels)
        {
            ASSERT_FALSE(std::isnan(p.r) || std::isnan(p.g) || std::isnan(p.b));
            if (std::max({p.r, p.g, p.b}) > 0.02f)
                ++litCount;
            else
                ++darkCount;
        }
        EXPECT_GT(litCount, 200u) << "Spline lake interior should render visible water pixels";
        EXPECT_GT(darkCount, 200u) << "Spline lake concave cutout and outer margin should remain unlit";

        // Submerge the camera inside the lake at (-6, -2, -6) looking upward through Snell's window.
        const glm::mat4 uwView = glm::lookAtLH(glm::vec3(-6.0f, -2.0f, -6.0f), glm::vec3(-6.0f, 1.0f, -2.0f),
                                               glm::vec3(0.0f, 1.0f, 0.0f));
        const glm::mat4 uwProj = glm::perspectiveFovLH(glm::radians(60.0f), 1.0f, 1.0f, 50.0f, 0.2f);
        camera.view = Mathematics::Matrix4x4(uwView);
        camera.proj = Mathematics::Matrix4x4(uwProj);
        camera.viewProj = Mathematics::Matrix4x4(uwProj * uwView);
        camera.cameraPos = Mathematics::Vector4(-6.0f, -2.0f, -6.0f, 1.0f);
        services.Views().SetCameraData(cameraId, ::GameEngine::Tests::TestCameraWithEye(camera), {0.2f, 50.0f});

        std::vector<glm::vec4> underwaterPixels;
        ASSERT_NO_FATAL_FAILURE(renderAndReadback(2u, underwaterPixels));

        float maxChannel = 0.0f;
        for (const auto& p : underwaterPixels)
        {
            ASSERT_FALSE(std::isnan(p.r) || std::isnan(p.g) || std::isnan(p.b));
            maxChannel = std::max({maxChannel, p.r, p.g, p.b});
        }
        EXPECT_GT(maxChannel, 0.01f) << "Submerged lake camera should render underwater overlay without NaNs";
    }
    services.Shutdown();
    device->Shutdown();
}

TEST(LakeFeatureGpuTests, NoRainLeavesLakeSurfaceFreeOfDirtyUploadRingRainBounds)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    Engine::Renderer::RenderServices services;
    ASSERT_TRUE(services.Initialize(device.get()));
    {
        using namespace Rendering;
        namespace P = Engine::Renderer::Pipeline;

        constexpr uint32_t kSize = 64u;
        constexpr uint64_t kWorldId = 654u;

        const auto cameraId = services.Views().AllocateCamera("LakeDirtyRingCam");
        CameraData camera{};
        const glm::mat4 viewMat = glm::lookAtLH(glm::vec3(0.0f, 12.0f, 0.0f), glm::vec3(0.0f, 0.0f, 0.0f),
                                                glm::vec3(0.0f, 0.0f, 1.0f));
        const glm::mat4 projMat = MakeOrthoReverseZLH(25.0f, 0.5f, 50.0f);
        camera.view = Mathematics::Matrix4x4(viewMat);
        camera.proj = Mathematics::Matrix4x4(projMat);
        camera.viewProj = Mathematics::Matrix4x4(projMat * viewMat);
        camera.cameraPos = Mathematics::Vector4(0.0f, 12.0f, 0.0f, 1.0f);
        services.Views().SetCameraData(cameraId, ::GameEngine::Tests::TestCameraWithEye(camera), {0.5f, 50.0f});

        const auto viewId = services.Views().AllocateView("LakeDirtyRingView", cameraId);
        services.Views().SetViewWorldId(viewId, kWorldId);
        services.Views().SetViewRenderLayerMask(viewId, RenderLayerMask::Default());

        auto& lakeFeature = services.EnsureFeature<LakeRenderFeature>();
        LakeSnapshot snap{};
        snap.EntityBits = 777u;
        snap.Center = {0.0f, 0.0f, 0.0f};
        snap.ScaledHalfExtents = {15.0f, 12.0f};
        snap.Surface.Shape = Components::LakeShape::Ellipse;
        snap.Surface.GridDivisions = 48u;
        snap.Surface.PlanarReflections = false;

        LakeLightingState lighting{};
        lighting.SunDirToLight = {0.35f, 0.75f, 0.55f};
        lighting.SunColor = {2.5f, 2.4f, 2.2f};
        lighting.SkyHorizon = {0.6f, 0.72f, 0.85f};
        lighting.SkyZenith = {0.22f, 0.42f, 0.72f};
        lighting.TimeSeconds = 1.5f;

        const LakeSnapshot lakes[] = {snap};
        lakeFeature.SyncLakes(services, kWorldId, lakes, lighting);

        P::RenderPipelineNodeRegistry registry;
        ASSERT_TRUE(registry.Register("ViewParamsUpload",
                                      [] { return std::make_unique<P::Nodes::ViewParamsUploadNode>(); }, true));
        ASSERT_TRUE(registry.Register("Ocean", [] { return std::make_unique<OceanRenderNode>(); }, true));

        P::RenderPipelineBlueprint blueprint;
        blueprint.pipelineName = "LakeDirtyRingTest";
        P::RenderPipelineBlueprint::Pass upload{};
        upload.id = "Params";
        upload.type = "ViewParamsUpload";
        upload.enabled = upload.perView = true;
        upload.passJson = R"({"buffer":"ViewParams"})";
        P::RenderPipelineBlueprint::Pass ocean{};
        ocean.id = "OceanUnderwater";
        ocean.type = "Ocean";
        ocean.enabled = ocean.perView = true;
        ocean.passJson = R"({"mode":"underwater"})";
        blueprint.passes = {upload, ocean};

        P::RenderPipelineInstance pipeline(services, registry);
        pipeline.SetBlueprint(blueprint);

        RenderGraph::RGResourcePool persistent(device.get());
        RenderGraph::RGTransientPool transient(device.get());
        // Single-slot ring so frame 3 deterministically reuses memory dirtied in frame 2.
        RenderGraph::RGUploadRing ring(device.get(), 1, 1024 * 1024);
        RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);

        auto renderAndReadback = [&](uint64_t frameIndex, std::vector<glm::vec4>& outPixels)
        {
            frame.BeginFrame(frameIndex);
            TextureDesc colorDesc{};
            colorDesc.width = kSize;
            colorDesc.height = kSize;
            colorDesc.depth = colorDesc.mipLevels = colorDesc.arrayLayers = colorDesc.sampleCount = 1u;
            colorDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
            colorDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource |
                                                    TextureUsage::TransferSrc);
            const auto colorRg = frame.CreateTexture("LakeDirtyColor", colorDesc);

            TextureDesc depthDesc = colorDesc;
            depthDesc.format = static_cast<uint32_t>(TextureFormat::D32_FLOAT);
            depthDesc.usage = static_cast<uint32_t>(TextureUsage::DepthStencil | TextureUsage::ShaderResource);
            const auto depthRg = frame.CreateTexture("LakeDirtyDepth", depthDesc);

            frame.AddPass(
                "ClearTargets", PassPhase::kDefault,
                [colorRg, depthRg](RenderGraph::RGPassBuilder& p)
                {
                    p.AttachColor(0u, colorRg,
                                  {.Load = RenderGraph::RGLoadOp::Clear,
                                   .Store = RenderGraph::RGStoreOp::Store,
                                   .Clear = {.Color = {0.0f, 0.0f, 0.0f, 1.0f}}});
                    p.AttachDepth(depthRg,
                                  {.Load = RenderGraph::RGLoadOp::Clear,
                                   .Store = RenderGraph::RGStoreOp::Store,
                                   .Clear = {.Depth = 0.0f}},
                                  RenderGraph::RGDepthAccess::ReadWrite);
                },
                [](RenderGraph::RGContext&) {});

            std::vector<P::ViewTargetsRG> targets{{viewId, colorRg, depthRg, {}}};
            pipeline.Declare(frame, targets, services.Views().GetViews());

            auto ticket = RequestTextureReadbackRG(device.get(), frame, colorRg, "LakeDirtyReadback");
            ASSERT_NE(ticket, nullptr);

            frame.Execute();
            OnFrameSubmittedReadbacksRG(frame, frame.SubmissionToken());
            device->WaitForIdle();

            ViewReadbackResult readback{};
            ASSERT_TRUE(ticket->TryGet(readback));
            outPixels.resize(size_t(kSize) * size_t(kSize));
            for (uint32_t py = 0; py < kSize; ++py)
            {
                const uint8_t* row = readback.pixels.data() + size_t(py) * size_t(kSize) * 8u;
                for (uint32_t px = 0; px < kSize; ++px)
                {
                    uint16_t h[4] = {};
                    std::memcpy(h, row + size_t(px) * 8u, 8u);
                    outPixels[size_t(py) * kSize + px] = glm::vec4(
                        glm::unpackHalf1x16(h[0]), glm::unpackHalf1x16(h[1]), glm::unpackHalf1x16(h[2]),
                        glm::unpackHalf1x16(h[3]));
                }
            }
        };

        std::vector<glm::vec4> cleanPixels;
        ASSERT_NO_FATAL_FAILURE(renderAndReadback(1u, cleanPixels));

        // Poison the upload ring with positive floats (0.25f satisfies RainBounds.z > 0 inside lake XZ).
        frame.BeginFrame(2u);
        constexpr size_t kPoisonFloats = 16384u; // 64 KiB
        const auto poison = frame.AllocUpload(kPoisonFloats * sizeof(float), 256u);
        ASSERT_TRUE(poison.Valid());
        std::fill_n(static_cast<float*>(poison.Ptr), kPoisonFloats, 0.25f);
        frame.Execute();
        device->WaitForIdle();

        std::vector<glm::vec4> afterDirtyPixels;
        ASSERT_NO_FATAL_FAILURE(renderAndReadback(3u, afterDirtyPixels));

        float maxDelta = 0.0f;
        for (size_t i = 0; i < cleanPixels.size(); ++i)
        {
            const glm::vec4& a = cleanPixels[i];
            const glm::vec4& b = afterDirtyPixels[i];
            ASSERT_FALSE(std::isnan(b.r) || std::isnan(b.g) || std::isnan(b.b));
            maxDelta = std::max({maxDelta, std::abs(a.r - b.r), std::abs(a.g - b.g), std::abs(a.b - b.b)});
        }
        EXPECT_LT(maxDelta, 1e-3f)
            << "Dirty upload-ring bytes must not leak into LakeParamsGPU.RainBounds when rain is off";
    }
    services.Shutdown();
    device->Shutdown();
}
