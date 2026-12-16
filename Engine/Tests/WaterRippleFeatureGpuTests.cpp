#include "Ocean/OceanRenderNode.h"
#include "Ocean/WaterRippleFeature.h"

#include "AssetCore/GUID.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/Pipeline/Nodes/ViewParamsUploadNode.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ViewReadbackUtils.h"
#include "Engine/Rendering/WorldDrawTypes.h"
#include "Mathematics/MatrixOps.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/GPUInstanceDepthClass.h"
#include "Rendering/Core/GPUInstanceWorldKey.h"
#include "Rendering/Core/GPUScene.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGResourcePool.h"
#include "Rendering/Core/RenderGraph/RGTransientPool.h"
#include "Rendering/Core/RenderGraph/RGUploadRing.h"
#include "Rendering/Core/ViewParamsLayout.h"
#include "Rendering/Materials/MaterialBuildContext.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "RenderServicesTestAccess.h"
#include "StagedTestPaths.h"
#include "TestCameraEye.h"
#include "TestDeviceHelper.h"
#include "TestTempDir.h"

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
// Reversed-Z left-handed orthographic projection mapping z in [nearZ, farZ] to depth in [1, 0].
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

TEST(WaterRippleFeatureGpuTests, UploadsRgba8TextureOnlyWhenRevisionAdvances)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    Engine::Renderer::RenderServices services;
    ASSERT_TRUE(services.Initialize(device.get()));
    auto& feature = services.EnsureFeature<WaterRippleFeature>();

    WaterRipplePoolSnapshot snap{};
    snap.EntityBits = 7u;
    snap.Desc.BoundsMinXZ = {-2.0f, -2.0f};
    snap.Desc.BoundsMaxXZ = {2.0f, 2.0f};
    snap.Desc.Width = 64u;
    snap.Desc.Height = 64u;
    snap.WaterY = 1.5f;
    snap.NormalStrength = 3.0f;
    const WaterRipplePoolSnapshot pools[] = {snap};
    feature.SyncPools(services, 99u, pools, {}, 1.0f / 60.0f);

    namespace RG = Rendering::RenderGraph;
    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2, 256 * 1024);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);

    frame.BeginFrame(1u);
    WaterRippleGpuBinding binding1{};
    ASSERT_TRUE(feature.DeclareUploadRG(frame, 99u, 7u, binding1));
    EXPECT_TRUE(binding1.Texture.IsValid());
    EXPECT_TRUE(binding1.Handle.IsValid());
    EXPECT_TRUE(binding1.UploadedThisFrame);
    EXPECT_NEAR(binding1.BoundsXZ.x, -2.0f, 1e-5f);
    EXPECT_NEAR(binding1.BoundsXZ.z, 0.25f, 1e-5f);
    EXPECT_NEAR(binding1.WaterParams.x, 1.5f, 1e-5f);

    // Unchanged quiescent pool skips GPU staging upload and reuses the resident texture.
    frame.BeginFrame(2u);
    WaterRippleGpuBinding binding2{};
    ASSERT_TRUE(feature.DeclareUploadRG(frame, 99u, 7u, binding2));
    EXPECT_FALSE(binding2.UploadedThisFrame);
    EXPECT_EQ(binding2.Handle, binding1.Handle);

    // Injecting a splash advances revision and triggers a fresh upload into the same texture.
    ASSERT_TRUE(feature.InjectSplash(99u, 0.0f, 1.5f, 0.0f, 0.35f, 0.12f));
    frame.BeginFrame(3u);
    WaterRippleGpuBinding binding3{};
    ASSERT_TRUE(feature.DeclareUploadRG(frame, 99u, 7u, binding3));
    EXPECT_TRUE(binding3.UploadedThisFrame);
    EXPECT_EQ(binding3.Handle, binding1.Handle);
    EXPECT_GT(binding3.Revision, binding1.Revision);

    services.Shutdown();
    device->Shutdown();
}

TEST(WaterRippleFeatureGpuTests, OceanRenderNodeDrawsStandalonePerturbedRipplePoolOnHeadlessGpu)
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
        constexpr uint64_t kWorldId = 123u;

        // Top-down orthographic camera covering [-2.5, +2.5] in X and Z; the pool covers [-2.0, +2.0] so
        // interior pixels land on the water surface while outer corners stay untouched black background.
        const auto cameraId = services.Views().AllocateCamera("RipplePoolTopDown");
        CameraData camera{};
        const glm::mat4 viewMat = glm::lookAtLH(glm::vec3(0.0f, 4.0f, 0.0f), glm::vec3(0.0f, 0.0f, 0.0f),
                                                glm::vec3(0.0f, 0.0f, 1.0f));
        const glm::mat4 projMat = MakeOrthoReverseZLH(2.5f, 0.5f, 20.0f);
        camera.view = Mathematics::Matrix4x4(viewMat);
        camera.proj = Mathematics::Matrix4x4(projMat);
        camera.viewProj = Mathematics::Matrix4x4(projMat * viewMat);
        camera.cameraPos = Mathematics::Vector4(0.0f, 4.0f, 0.0f, 1.0f);
        services.Views().SetCameraData(cameraId, ::GameEngine::Tests::TestCameraWithEye(camera), {0.5f, 20.0f});

        const auto viewId = services.Views().AllocateView("RipplePoolView", cameraId);
        services.Views().SetViewWorldId(viewId, kWorldId);
        services.Views().SetViewRenderLayerMask(viewId, RenderLayerMask::Default());

        auto& feature = services.EnsureFeature<WaterRippleFeature>();
        WaterRipplePoolSnapshot snap{};
        snap.EntityBits = 42u;
        snap.Desc.BoundsMinXZ = {-2.0f, -2.0f};
        snap.Desc.BoundsMaxXZ = {2.0f, 2.0f};
        snap.Desc.Width = 64u;
        snap.Desc.Height = 64u;
        snap.Desc.MaxAmplitude = 0.25f;
        snap.WaterY = 0.0f;
        snap.NormalStrength = 6.0f;
        const WaterRipplePoolSnapshot pools[] = {snap};
        feature.SyncPools(services, kWorldId, pools, {}, 1.0f / 60.0f);

        P::RenderPipelineNodeRegistry registry;
        ASSERT_TRUE(registry.Register("ViewParamsUpload",
                                      [] { return std::make_unique<P::Nodes::ViewParamsUploadNode>(); }, true));
        ASSERT_TRUE(registry.Register("Ocean", [] { return std::make_unique<OceanRenderNode>(); }, true));

        P::RenderPipelineBlueprint blueprint;
        blueprint.pipelineName = "WaterRipplePoolGpuTest";
        P::RenderPipelineBlueprint::Pass upload{};
        upload.id = "Params";
        upload.type = "ViewParamsUpload";
        upload.enabled = upload.perView = true;
        upload.passJson = R"({"buffer":"ViewParams"})";
        P::RenderPipelineBlueprint::Pass ocean{};
        ocean.id = "OceanSurface";
        ocean.type = "Ocean";
        ocean.enabled = ocean.perView = true;
        ocean.passJson = R"({"mode":"underwater"})";
        blueprint.passes = {upload, ocean};

        P::RenderPipelineInstance pipeline(services, registry);
        pipeline.SetBlueprint(blueprint);

        RenderGraph::RGResourcePool persistent(device.get());
        RenderGraph::RGTransientPool transient(device.get());
        RenderGraph::RGUploadRing ring(device.get(), 2, 512 * 1024);
        RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);

        auto renderAndReadback = [&](uint64_t frameIndex, std::vector<glm::vec4>& outPixels) {
            frame.BeginFrame(frameIndex);
            TextureDesc colorDesc{};
            colorDesc.width = kSize;
            colorDesc.height = kSize;
            colorDesc.depth = colorDesc.mipLevels = colorDesc.arrayLayers = colorDesc.sampleCount = 1u;
            colorDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
            colorDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource |
                                                    TextureUsage::TransferSrc);
            const auto colorRg = frame.CreateTexture("PoolColor", colorDesc);

            TextureDesc depthDesc = colorDesc;
            depthDesc.format = static_cast<uint32_t>(TextureFormat::D32_FLOAT);
            depthDesc.usage = static_cast<uint32_t>(TextureUsage::DepthStencil | TextureUsage::ShaderResource);
            const auto depthRg = frame.CreateTexture("PoolDepth", depthDesc);

            // Clear background to black and Reversed-Z depth to far plane (0.0) so water at y=0 passes.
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

            auto ticket = RequestTextureReadbackRG(device.get(), frame, colorRg, "PoolReadback");
            ASSERT_NE(ticket, nullptr);

            frame.Execute();
            OnFrameSubmittedReadbacksRG(frame, frame.SubmissionToken());
            device->WaitForIdle();

            ViewReadbackResult readback{};
            ASSERT_TRUE(ticket->TryGet(readback));
            ASSERT_EQ(readback.width, kSize);
            ASSERT_EQ(readback.height, kSize);
            ASSERT_EQ(readback.format, TextureFormat::R16G16B16A16_FLOAT);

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

        // Frame 1: quiescent pool renders lit water inside [-2, 2] without any OceanSurface present, while
        // corner pixels outside the pool stay black.
        std::vector<glm::vec4> calmPixels;
        ASSERT_NO_FATAL_FAILURE(renderAndReadback(1u, calmPixels));
        const glm::vec4 cornerCalm = calmPixels[1u * kSize + 1u];
        EXPECT_LT(std::max({cornerCalm.r, cornerCalm.g, cornerCalm.b}), 0.01f)
            << "Corner outside WaterRipplePool bounds should remain background black";
        const glm::vec4 centerCalm = calmPixels[(kSize / 2u) * kSize + (kSize / 2u)];
        EXPECT_GT(std::max({centerCalm.r, centerCalm.g, centerCalm.b}), 0.08f)
            << "Standalone WaterRipplePool center should render visible water shading";

        // Frame 2: inject a central splash and step 6 ticks so a ring wave radiates with sloped normals.
        ASSERT_TRUE(feature.InjectSplash(kWorldId, 0.0f, 0.0f, 0.0f, 0.55f, 0.25f));
        for (int step = 0; step < 6; ++step)
            feature.SyncPools(services, kWorldId, pools, {}, 1.0f / 60.0f);

        std::vector<glm::vec4> rippledPixels;
        ASSERT_NO_FATAL_FAILURE(renderAndReadback(2u, rippledPixels));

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
                if (d > 0.02f)
                    ++changedPixels;
            }
        }
        EXPECT_GT(maxDiff, 0.05f) << "Ripple splash should visibly perturb rendered pool shading";
        EXPECT_GE(changedPixels, 16u) << "Expanding ripple wavefront should affect multiple interior pixels";
    }
    services.Shutdown();
    device->Shutdown();
}

TEST(WaterRippleFeatureGpuTests, DeclareActivePoolForWorldSelectsEnclosingOrNearestAndBindsFallback)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    Engine::Renderer::RenderServices services;
    ASSERT_TRUE(services.Initialize(device.get()));
    auto& feature = services.EnsureFeature<WaterRippleFeature>();

    WaterRipplePoolSnapshot poolA{};
    poolA.EntityBits = 11u;
    poolA.Desc.BoundsMinXZ = {-2.0f, -2.0f};
    poolA.Desc.BoundsMaxXZ = {2.0f, 2.0f};
    poolA.Desc.Width = 32u;
    poolA.Desc.Height = 32u;
    poolA.WaterY = 1.8f;
    poolA.NormalStrength = 2.5f;
    poolA.InteractionHeightBand = 0.9f;

    WaterRipplePoolSnapshot poolB{};
    poolB.EntityBits = 22u;
    poolB.Desc.BoundsMinXZ = {38.0f, -2.0f};
    poolB.Desc.BoundsMaxXZ = {42.0f, 2.0f};
    poolB.Desc.Width = 32u;
    poolB.Desc.Height = 32u;
    poolB.WaterY = 2.4f;
    poolB.NormalStrength = 3.0f;
    poolB.InteractionHeightBand = 1.2f;

    const WaterRipplePoolSnapshot pools[] = {poolA, poolB};
    feature.SyncPools(services, 7u, pools, {}, 1.0f / 60.0f);
    ASSERT_TRUE(feature.InjectSplash(7u, 0.0f, 1.8f, 0.0f, 0.35f, 0.15f));
    ASSERT_TRUE(feature.InjectSplash(7u, 40.0f, 2.4f, 0.0f, 0.35f, 0.15f));

    namespace RG = Rendering::RenderGraph;
    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2, 256 * 1024);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);

    frame.BeginFrame(1u);
    WaterRippleGpuBinding emptyBinding{};
    EXPECT_FALSE(feature.DeclareActivePoolForWorldRG(frame, 999u, {0.0f, 1.8f, 0.0f}, emptyBinding));

    WaterRippleGpuBinding selectedA{};
    ASSERT_TRUE(feature.DeclareActivePoolForWorldRG(frame, 7u, {0.5f, 1.8f, 0.5f}, selectedA));
    EXPECT_NEAR(selectedA.BoundsXZ.x, -2.0f, 1e-5f);
    EXPECT_NEAR(selectedA.WaterParams.x, 1.8f, 1e-5f);
    EXPECT_NEAR(selectedA.InteractionHeightBand, 0.9f, 1e-5f);

    WaterRippleGpuBinding selectedB{};
    ASSERT_TRUE(feature.DeclareActivePoolForWorldRG(frame, 7u, {40.5f, 2.4f, 0.0f}, selectedB));
    EXPECT_NEAR(selectedB.BoundsXZ.x, 38.0f, 1e-5f);
    EXPECT_NEAR(selectedB.WaterParams.x, 2.4f, 1e-5f);
    EXPECT_NEAR(selectedB.InteractionHeightBand, 1.2f, 1e-5f);

    // Nearest pool outside all bounds (x = 15 is 13m from poolA vs 23m from poolB).
    WaterRippleGpuBinding selectedNearest{};
    ASSERT_TRUE(feature.DeclareActivePoolForWorldRG(frame, 7u, {15.0f, 2.0f, 0.0f}, selectedNearest));
    EXPECT_NEAR(selectedNearest.BoundsXZ.x, -2.0f, 1e-5f);

    // Multi-pool active query returns both pools sorted nearest-first around focusPosWS.
    std::vector<WaterRippleGpuBinding> multiBindings;
    ASSERT_TRUE(feature.DeclareActivePoolsForWorldRG(frame, 7u, {0.5f, 1.8f, 0.5f}, 4u, multiBindings));
    ASSERT_EQ(multiBindings.size(), 2u);
    EXPECT_NEAR(multiBindings[0].BoundsXZ.x, -2.0f, 1e-5f);
    EXPECT_NEAR(multiBindings[1].BoundsXZ.x, 38.0f, 1e-5f);
    EXPECT_TRUE(multiBindings[0].Texture.IsValid());
    EXPECT_TRUE(multiBindings[1].Texture.IsValid());

    // Direct pool splash and clear APIs mutate the targeted pool and update SampleAnyHeightWorld.
    ASSERT_TRUE(feature.InjectPoolSplash(7u, 11u, 0.0f, 0.0f, 0.4f, 0.15f));
    EXPECT_GT(std::abs(feature.SampleAnyHeightWorld(7u, 0.0f, 1.8f, 0.0f)), 1e-3f);
    ASSERT_TRUE(feature.ClearPoolRipples(7u, 11u));
    EXPECT_FLOAT_EQ(feature.SampleAnyHeightWorld(7u, 0.0f, 1.8f, 0.0f), 0.0f);

    // BuildPassResourcesRG binds fallback WaterRipplePoolUBO and ge_waterRipplePoolTex when inactive.
    const auto resources = Engine::Renderer::RenderServicesTestAccess::BuildPassResources(
        services, frame, 0u,
        Rendering::MaterialKeyword::Instanced | Rendering::MaterialKeyword::ForwardPlus,
        Rendering::BufferHandle{}, 0u);
    bool hasTex = false;
    for (const auto& t : resources.Textures)
    {
        if (t.Name == HashStringId("ge_waterRipplePoolTex") && t.Texture.IsValid())
            hasTex = true;
    }
    EXPECT_TRUE(hasTex);

    bool hasPoolUbo = false;
    for (const auto& b : resources.Buffers)
    {
        if (b.Name == HashStringId("WaterRipplePoolUBO") && b.Buffer.IsValid())
            hasPoolUbo = true;
    }
    EXPECT_TRUE(hasPoolUbo);

    services.Shutdown();
    device->Shutdown();
}

TEST(WaterRippleFeatureGpuTests, WorldPassPuddleGroundVisiblyPerturbsPixelsOnSplash)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    const std::filesystem::path shaderDir = TestPaths::StagedRenderingShadersDir();
    if (!std::filesystem::is_directory(shaderDir))
        GTEST_SKIP() << "Staged rendering shaders directory not found: " << shaderDir.string();

    TestUtils::ScopedTempDir tempDir{TestUtils::MakeUniqueTempDirectory("ge_water_ripple_puddle_gpu")};

    Engine::Renderer::RenderServices services;
    ASSERT_TRUE(services.Initialize(device.get()));
    {
        using namespace Rendering;
        namespace RG = Rendering::RenderGraph;

        MaterialBuildContext context{};
        context.AdapterShaderDir = shaderDir;
        context.CacheRoot = tempDir.Path() / "Cache";
        context.IncludeDirs = {shaderDir};
        context.ProjectRoots = {tempDir.Path()};
        services.Materials().SetMaterialBuildContext(context);

        MaterialDocument doc{};
        doc.materialName = "GpuTestPuddleGround";
        doc.lightingModel = "StandardPBR";
        doc.surfaceShader = "Surfaces/puddle_ground.glsl";
        doc.alphaMode = MaterialAlphaMode::Opaque;
        doc.doubleSided = true;
        doc.properties["puddleCoverage"] = 1.0f;
        doc.properties["rainIntensity"] = 0.0f;
        doc.properties["waterNormalStrength"] = 0.0f;
        doc.properties["rippleStrength"] = 0.0f;
        doc.properties["waterRoughness"] = 0.10f;
        doc.properties["groundColor"] = std::vector<float>{0.35f, 0.45f, 0.55f};
        doc.properties["wetDarkening"] = 0.25f;
        doc.properties["grainStrength"] = 0.0f;

        const Engine::Renderer::Material* material =
            services.Materials().RegisterMaterialFromDocument(GUID::Generate(), doc);
        ASSERT_NE(material, nullptr);

        const Mesh planeMesh = Engine::Renderer::PrimitiveGenerator::GeneratePlane(2.0f);
        const MeshGPUHandle meshHandle =
            services.GetMeshGPURegistry().RegisterSubmesh({GUID::Generate(), 0u}, planeMesh);
        const MeshGPUEntry* meshEntry = services.GetMeshGPURegistry().Find(meshHandle);
        ASSERT_NE(meshEntry, nullptr);

        constexpr uint32_t kSize = 64u;
        constexpr uint64_t kWorldId = 55u;

        // Oblique camera looking at the puddle quad at y=0 so specular/diffuse shading responds strongly to slope.
        const auto cameraId = services.Views().AllocateCamera("PuddleWorldPassCamera");
        CameraData camera{};
        const Mathematics::Vector3 eye{0.0f, 2.8f, -2.8f};
        const Mathematics::Vector3 target{0.0f, 0.0f, 0.0f};
        camera.view = Mathematics::MakeLookAtLH(eye, target, Mathematics::Vector3{0.0f, 1.0f, 0.0f});
        camera.proj = Mathematics::MakePerspectiveLH_ZO_ReverseZ(glm::radians(48.0f), 1.0f, 0.1f, 50.0f);
        camera.viewProj = camera.proj * camera.view;
        camera.cameraPos = Mathematics::Vector4(eye.x, eye.y, eye.z, 1.0f);
        services.Views().SetCameraData(cameraId, ::GameEngine::Tests::TestCameraWithEye(camera), {0.1f, 50.0f});

        const auto viewId = services.Views().AllocateView("PuddleWorldPassView", cameraId);
        services.Views().SetViewWorldId(viewId, kWorldId);
        services.Views().SetViewRenderLayerMask(viewId, RenderLayerMask::Default());
        ViewClearConfig clear{};
        clear.clearColor = true;
        clear.clearColorValue = ColorLinear(0.0f, 0.0f, 0.0f, 0.0f);
        clear.clearDepth = true;
        clear.clearDepthValue = 0.0f;
        services.Views().SetViewTargets(viewId, 0u, 0u, 0u, clear);

        GPUInstance instance{};
        instance.transform = Mathematics::Matrix4x4::Identity();
        instance.prevTransform = Mathematics::Matrix4x4::Identity();
        instance.normalMatrixCol0 = Mathematics::Vector3(1.0f, 0.0f, 0.0f);
        instance.normalMatrixCol1 = Mathematics::Vector4(0.0f, 1.0f, 0.0f, 0.0f);
        instance.normalMatrixCol2 = Mathematics::Vector4(0.0f, 0.0f, 1.0f, 0.0f);
        instance.renderLayerMask = RenderLayerMask::Default().Bits;
        instance.meshIndex = meshEntry->gpuMeshIndex;
        instance.materialIndex = material->GetGpuSceneMaterialIndex();
        instance.flags = DepthClassInstanceFlagBits(
                             services.Materials().GetMaterialDepthClass(instance.materialIndex)) |
                         (PackWorldKey16(kWorldId) << 16);
        instance.boundingCenter = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
        instance.boundingRadius = 4.0f;
        const Engine::Renderer::WorldSubmissionRecord sub{
            viewId, meshHandle, material, services.GetGPUScene()->AddInstance(instance),
            RenderLayerMask::Default(), 0u};
        const Engine::Renderer::WorldSubmissionRecord submissions[] = {sub};

        Engine::Renderer::ExtractedLight sun{};
        sun.type = Components::LightType::Directional;
        const glm::vec3 sunDir = glm::normalize(glm::vec3(0.45f, -0.75f, 0.45f));
        sun.directionWS[0] = sunDir.x;
        sun.directionWS[1] = sunDir.y;
        sun.directionWS[2] = sunDir.z;
        sun.color[0] = 1.0f;
        sun.color[1] = 1.0f;
        sun.color[2] = 1.0f;
        sun.intensity = 8.0f;
        sun.SortId = 1u;

        // Register two pools (puddle quad in poolA, neighbor in poolB) to exercise multi-pool UBO + bindless path.
        auto& feature = services.EnsureFeature<WaterRippleFeature>();
        WaterRipplePoolSnapshot poolA{};
        poolA.EntityBits = 101u;
        poolA.Desc.BoundsMinXZ = {-2.0f, -2.0f};
        poolA.Desc.BoundsMaxXZ = {2.0f, 2.0f};
        poolA.Desc.Width = 64u;
        poolA.Desc.Height = 64u;
        poolA.Desc.MaxAmplitude = 0.25f;
        poolA.WaterY = 0.0f;
        poolA.NormalStrength = 6.0f;
        poolA.RenderStandaloneSurface = false;

        WaterRipplePoolSnapshot poolB{};
        poolB.EntityBits = 202u;
        poolB.Desc.BoundsMinXZ = {6.0f, -2.0f};
        poolB.Desc.BoundsMaxXZ = {10.0f, 2.0f};
        poolB.Desc.Width = 32u;
        poolB.Desc.Height = 32u;
        poolB.Desc.MaxAmplitude = 0.25f;
        poolB.WaterY = 0.0f;
        poolB.NormalStrength = 6.0f;
        poolB.RenderStandaloneSurface = false;

        const WaterRipplePoolSnapshot pools[] = {poolA, poolB};
        feature.SyncPools(services, kWorldId, pools, {}, 1.0f / 60.0f);

        RG::RGResourcePool persistent(device.get());
        RG::RGTransientPool transient(device.get());
        RG::RGUploadRing ring(device.get(), 2, 512 * 1024);

        auto renderFrame = [&](uint64_t frameIndex, std::vector<glm::vec4>& outPixels, uint32_t& outDrawnCount) {
            RG::RGFrame frame(device.get(), &persistent, &transient, &ring);
            frame.BeginFrame(frameIndex);
            services.Materials().Variants().SubmitPendingVariantCompiles();
            services.Materials().Variants().ApplyPendingVariantPublishes();
            services.Materials().Variants().PruneSettledConcreteWarmWaits();
            services.BeginWorldDrawFrame();
            services.GetPerFrameWritePool().BeginFrame(static_cast<uint32_t>(frameIndex));
            services.SubmitLight(kWorldId, sun);
            services.FinalizeWorldLights(kWorldId);
            services.SubmitWorldSubmissions(std::span<const Engine::Renderer::WorldSubmissionRecord>(submissions));
            services.BuildWorldBatchKeys();
            services.Materials().FinalizeFrameBuffers();
            if (services.GetGPUScene()->IsDirty())
                services.GetGPUScene()->FlushGPUBuffers();
            services.WriteViewLightBuffer(viewId);
            services.ScheduleGpuSkinningAndRetarget(frame);
            services.ScheduleViewCullingDispatches(frame, 1.0f / 60.0f);
            services.ScheduleWorldBucketerDispatches(frame);

            TextureDesc colorDesc{};
            colorDesc.width = kSize;
            colorDesc.height = kSize;
            colorDesc.depth = colorDesc.mipLevels = colorDesc.arrayLayers = colorDesc.sampleCount = 1u;
            colorDesc.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
            colorDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource |
                                                    TextureUsage::TransferSrc);
            const auto colorRg = frame.CreateTexture("PuddleWorldColor", colorDesc);

            TextureDesc depthDesc = colorDesc;
            depthDesc.format = static_cast<uint32_t>(TextureFormat::D32_FLOAT);
            depthDesc.usage = static_cast<uint32_t>(TextureUsage::DepthStencil | TextureUsage::ShaderResource);
            const auto depthRg = frame.CreateTexture("PuddleWorldDepth", depthDesc);

            ViewParamsUBO params{};
            Engine::Renderer::Pipeline::Nodes::ViewParamsUploadNode::PackCameraFields(
                services.Views().ResolveCameraData(viewId),
                services.Views().ResolveCameraRanges(viewId).CullingRange,
                kSize, kSize, params);
            params.ge_exposureParams[0] = 1.0f;
            const auto vpUpload = frame.AllocUpload(sizeof(params), 256);
            ASSERT_TRUE(vpUpload.Valid());
            std::memcpy(vpUpload.Ptr, &params, sizeof(params));
            ASSERT_TRUE(services.BindViewFrameBuffer(frame, viewId, HashStringId("ViewParams"), vpUpload.Buffer,
                                                     vpUpload.Offset, sizeof(params)));

            Engine::Renderer::RenderServices::WorldPassTargetsRG targets{};
            targets.Color = colorRg;
            targets.Depth = depthRg;
            const auto worldPass =
                services.AddWorldPassForView(frame, viewId, targets, MaterialKeyword::Instanced);
            ASSERT_TRUE(worldPass.Pass.IsValid());
            frame.MarkOutput(worldPass.EffectiveColor);

            auto ticket = RequestTextureReadbackRG(
                device.get(), frame, worldPass.EffectiveColor, "PuddleWorldReadback");
            ASSERT_NE(ticket, nullptr);

            frame.Execute();
            OnFrameSubmittedReadbacksRG(frame, frame.SubmissionToken());
            device->WaitForIdle();

            ViewReadbackResult rb{};
            ASSERT_TRUE(ticket->TryGet(rb));
            ASSERT_EQ(rb.pixels.size(), size_t(kSize) * size_t(kSize) * 4u);
            outPixels.resize(size_t(kSize) * size_t(kSize));
            outDrawnCount = 0u;
            for (size_t i = 0; i < outPixels.size(); ++i)
            {
                const uint8_t* p = &rb.pixels[i * 4u];
                outPixels[i] = glm::vec4(p[0], p[1], p[2], p[3]) / 255.0f;
                if (p[3] > 0u)
                    ++outDrawnCount;
            }
        };

        std::vector<glm::vec4> calmPixels;
        std::vector<glm::vec4> prevPixels;
        uint64_t nextFrame = 1u;
        bool settled = false;
        for (int attempt = 0; attempt < 24; ++attempt)
        {
            uint32_t drawn = 0u;
            ASSERT_NO_FATAL_FAILURE(renderFrame(nextFrame++, calmPixels, drawn));
            if (drawn > 64u && prevPixels == calmPixels)
            {
                settled = true;
                break;
            }
            prevPixels = calmPixels;
        }
        ASSERT_TRUE(settled) << "Puddle ground quad did not finish async shader compilation and settle";

        ASSERT_TRUE(feature.InjectSplash(kWorldId, 0.0f, 0.0f, 0.0f, 0.65f, 0.25f));
        for (int step = 0; step < 6; ++step)
            feature.SyncPools(services, kWorldId, pools, {}, 1.0f / 60.0f);

        std::vector<glm::vec4> splashedPixels;
        uint32_t splashedDrawn = 0u;
        ASSERT_NO_FATAL_FAILURE(renderFrame(nextFrame++, splashedPixels, splashedDrawn));
        ASSERT_GT(splashedDrawn, 64u);

        float maxDiff = 0.0f;
        uint32_t changedPixels = 0u;
        for (size_t i = 0; i < calmPixels.size(); ++i)
        {
            if (calmPixels[i].a < 0.5f || splashedPixels[i].a < 0.5f)
                continue;
            const float d = std::max({std::abs(calmPixels[i].r - splashedPixels[i].r),
                                      std::abs(calmPixels[i].g - splashedPixels[i].g),
                                      std::abs(calmPixels[i].b - splashedPixels[i].b)});
            maxDiff = std::max(maxDiff, d);
            if (d > 0.008f)
                ++changedPixels;
        }
        EXPECT_GT(maxDiff, 0.01f)
            << "Injected WaterRipplePool splash should visibly perturb puddle_ground pixels through world pass";
        EXPECT_GE(changedPixels, 8u)
            << "Ripple wavefront should perturb multiple puddle_ground pixels";
    }
    services.Shutdown();
    device->Shutdown();
}
