#include "Ocean/OceanRenderNode.h"
#include "Ocean/ShallowWaterRenderFeature.h"

#include "Engine/Rendering/Pipeline/Nodes/ViewParamsUploadNode.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ViewReadbackUtils.h"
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

TEST(ShallowWaterFeatureGpuTests, RendersStandalonePondSprayAndFlatBreakdownOnHeadlessGpu)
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
        constexpr uint64_t kWorldId = 515u;

        const auto cameraId = services.Views().AllocateCamera("ShallowWaterTopDown");
        CameraData camera{};
        const glm::mat4 viewMat = glm::lookAtLH(glm::vec3(0.0f, 6.0f, 0.0f), glm::vec3(0.0f, 0.0f, 0.0f),
                                                glm::vec3(0.0f, 0.0f, 1.0f));
        const glm::mat4 projMat = MakeOrthoReverseZLH(7.0f, 0.5f, 30.0f);
        camera.view = Mathematics::Matrix4x4(viewMat);
        camera.proj = Mathematics::Matrix4x4(projMat);
        camera.viewProj = Mathematics::Matrix4x4(projMat * viewMat);
        camera.cameraPos = Mathematics::Vector4(0.0f, 6.0f, 0.0f, 1.0f);
        services.Views().SetCameraData(cameraId, ::GameEngine::Tests::TestCameraWithEye(camera), {0.5f, 30.0f});

        const auto viewId = services.Views().AllocateView("ShallowWaterTestView", cameraId);
        services.Views().SetViewWorldId(viewId, kWorldId);
        services.Views().SetViewRenderLayerMask(viewId, RenderLayerMask::Default());

        auto& feature = services.EnsureFeature<ShallowWaterRenderFeature>();
        ShallowWaterSnapshot snap{};
        snap.EntityBits = 77u;
        snap.Center = {0.0f, 0.0f, 0.0f};
        snap.ScaledHalfExtents = {4.5f, 4.5f};
        snap.Settings.Shape = Components::ShallowWaterShape::Ellipse;
        snap.Settings.GridResolution = 65u;
        snap.Settings.PlanarReflections = false;

        ShallowWaterLightingState lighting{};
        lighting.SunDirToLight = {-0.42f, 0.74f, -0.53f};
        lighting.SunColor = {2.5f, 2.3f, 2.0f};
        lighting.SkyHorizon = {0.62f, 0.76f, 0.79f};
        lighting.SkyZenith = {0.16f, 0.31f, 0.50f};

        const ShallowWaterSnapshot calmSnaps[] = {snap};
        feature.SyncShallowWaters(services, kWorldId, calmSnaps, {}, lighting, 0.016f);

        P::RenderPipelineNodeRegistry registry;
        ASSERT_TRUE(registry.Register("ViewParamsUpload",
                                      [] { return std::make_unique<P::Nodes::ViewParamsUploadNode>(); }, true));
        ASSERT_TRUE(registry.Register("Ocean", [] { return std::make_unique<OceanRenderNode>(); }, true));

        P::RenderPipelineBlueprint blueprint;
        blueprint.pipelineName = "ShallowWaterGpuTest";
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
        RenderGraph::RGUploadRing ring(device.get(), 2, 4 * 1024 * 1024);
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
            const auto colorRg = frame.CreateTexture("ShallowWaterColor", colorDesc);

            TextureDesc depthDesc = colorDesc;
            depthDesc.format = static_cast<uint32_t>(TextureFormat::D32_FLOAT);
            depthDesc.usage = static_cast<uint32_t>(TextureUsage::DepthStencil | TextureUsage::ShaderResource);
            const auto depthRg = frame.CreateTexture("ShallowWaterDepth", depthDesc);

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

            auto ticket = RequestTextureReadbackRG(device.get(), frame, colorRg, "ShallowWaterReadback");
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

        // Frame 1: calm standalone ShallowWater.
        std::vector<glm::vec4> calmPixels;
        ASSERT_NO_FATAL_FAILURE(renderAndReadback(1u, calmPixels));

        const glm::vec4 corner = calmPixels[1u * kSize + 1u];
        EXPECT_LT(std::max({corner.r, corner.g, corner.b}), 0.01f)
            << "Corner outside elliptical ShallowWater should stay background black";

        const glm::vec4 center = calmPixels[(kSize / 2u) * kSize + (kSize / 2u)];
        EXPECT_FALSE(std::isnan(center.r) || std::isnan(center.g) || std::isnan(center.b));
        EXPECT_GT(std::max({center.r, center.g, center.b}), 0.01f)
            << "Standalone ShallowWater center should render visible water shading";

        // Frame 2: active entry splash with breaking crown sheet and ballistic spray droplets.
        ASSERT_TRUE(feature.InjectSplash(kWorldId, 77u, 0.0f, 0.0f, 1.15f, 0.19f));
        for (int i = 0; i < 6; ++i)
            feature.SyncShallowWaters(services, kWorldId, calmSnaps, {}, lighting, 1.0f / 60.0f);

        std::vector<glm::vec4> splashPixels;
        ASSERT_NO_FATAL_FAILURE(renderAndReadback(2u, splashPixels));

        float maxDelta = 0.0f;
        for (uint32_t py = kSize / 4u; py < (kSize * 3u) / 4u; ++py)
        {
            for (uint32_t px = kSize / 4u; px < (kSize * 3u) / 4u; ++px)
            {
                const glm::vec4 a = calmPixels[size_t(py) * kSize + px];
                const glm::vec4 b = splashPixels[size_t(py) * kSize + px];
                ASSERT_FALSE(std::isnan(b.r) || std::isnan(b.g) || std::isnan(b.b));
                maxDelta = std::max({maxDelta, std::abs(a.r - b.r), std::abs(a.g - b.g), std::abs(a.b - b.b)});
            }
        }
        EXPECT_GT(maxDelta, 0.01f) << "Splash impact and spray should visibly perturb interior pixels";

        // Frame 3: Transparency = 0 flat OpeningBlue breakdown film.
        snap.Settings.Transparency = 0.0f;
        snap.Settings.Reflections = 0.0f;
        snap.Settings.Sunlight = 0.0f;
        snap.Settings.Foam = 0.0f;
        snap.Settings.Spray = 0.0f;
        const ShallowWaterSnapshot flatSnaps[] = {snap};
        feature.SyncShallowWaters(services, kWorldId, flatSnaps, {}, lighting, 1.0f / 60.0f);

        std::vector<glm::vec4> flatPixels;
        ASSERT_NO_FATAL_FAILURE(renderAndReadback(3u, flatPixels));
        const glm::vec4 flatCenter = flatPixels[(kSize / 2u) * kSize + (kSize / 2u)];
        EXPECT_FALSE(std::isnan(flatCenter.r) || std::isnan(flatCenter.g) || std::isnan(flatCenter.b));
        EXPECT_GT(flatCenter.b, flatCenter.r) << "Flat OpeningBlue breakdown should be predominantly blue";

        // Frame 4 & 5: Physical daylight EV 14.4 exposure calibration (no pre-exposure snapshot, so preExp = 1).
        // Stored radiance * viewExp must remain in display-referred range (~0.05..2.0), never ~1e-5 black.
        constexpr float kDaylightExp = 1.0f / 26000.0f;
        Engine::Renderer::PostProcessSettings daylightPP = services.GetWorldPostProcessSettings(kWorldId);
        daylightPP.Exposure = kDaylightExp;
        services.SetWorldPostProcessSettings(kWorldId, daylightPP);

        ShallowWaterLightingState daylightLighting{};
        daylightLighting.SunDirToLight = {-0.42f, 0.74f, -0.53f};
        daylightLighting.SunColor = {65000.0f, 60450.0f, 52000.0f};
        daylightLighting.SkyHorizon = {18600.0f, 22800.0f, 23700.0f};
        daylightLighting.SkyZenith = {4800.0f, 9300.0f, 15000.0f};

        // Frame 4: flat OpeningBlue under daylight EV 14.4.
        feature.SyncShallowWaters(services, kWorldId, flatSnaps, {}, daylightLighting, 1.0f / 60.0f);
        std::vector<glm::vec4> daylightFlatPixels;
        ASSERT_NO_FATAL_FAILURE(renderAndReadback(4u, daylightFlatPixels));
        const glm::vec4 dlFlatCenter = daylightFlatPixels[(kSize / 2u) * kSize + (kSize / 2u)];
        const glm::vec3 dlFlatDisplay = glm::vec3(dlFlatCenter) * kDaylightExp;
        EXPECT_FALSE(std::isnan(dlFlatDisplay.r) || std::isnan(dlFlatDisplay.g) || std::isnan(dlFlatDisplay.b));
        EXPECT_GT(std::max({dlFlatDisplay.r, dlFlatDisplay.g, dlFlatDisplay.b}), 0.05f)
            << "Daylight flat OpeningBlue should stay properly exposed after viewExp";
        EXPECT_LT(std::max({dlFlatDisplay.r, dlFlatDisplay.g, dlFlatDisplay.b}), 2.0f)
            << "Daylight flat OpeningBlue should not blow out after viewExp";
        EXPECT_GT(dlFlatDisplay.b, dlFlatDisplay.r);

        // Frame 5: full shaded pond under daylight EV 14.4.
        snap.Settings.Transparency = 1.0f;
        snap.Settings.Reflections = 1.0f;
        snap.Settings.Sunlight = 1.0f;
        snap.Settings.Foam = 1.0f;
        snap.Settings.Spray = 1.0f;
        const ShallowWaterSnapshot fullSnaps[] = {snap};
        feature.SyncShallowWaters(services, kWorldId, fullSnaps, {}, daylightLighting, 1.0f / 60.0f);
        std::vector<glm::vec4> daylightFullPixels;
        ASSERT_NO_FATAL_FAILURE(renderAndReadback(5u, daylightFullPixels));
        const glm::vec4 dlFullCenter = daylightFullPixels[(kSize / 2u) * kSize + (kSize / 2u)];
        const glm::vec3 dlFullDisplay = glm::vec3(dlFullCenter) * kDaylightExp;
        EXPECT_FALSE(std::isnan(dlFullDisplay.r) || std::isnan(dlFullDisplay.g) || std::isnan(dlFullDisplay.b));
        EXPECT_GT(std::max({dlFullDisplay.r, dlFullDisplay.g, dlFullDisplay.b}), 0.05f)
            << "Daylight shaded pond should stay properly exposed after viewExp";
        EXPECT_LT(std::max({dlFullDisplay.r, dlFullDisplay.g, dlFullDisplay.b}), 2.0f)
            << "Daylight shaded pond should not blow out after viewExp";
    }
    services.Shutdown();
    device->Shutdown();
}
