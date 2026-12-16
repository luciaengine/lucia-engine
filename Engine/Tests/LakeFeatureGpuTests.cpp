#include "Ocean/LakeRenderFeature.h"
#include "Ocean/OceanRenderNode.h"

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
