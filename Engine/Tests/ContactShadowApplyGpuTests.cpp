#include "Engine/Rendering/ContactShadowFeature.h"
#include "Engine/Rendering/Pipeline/Nodes/AONode.h"
#include "Engine/Rendering/Pipeline/Nodes/ViewParamsUploadNode.h"
#include "Engine/Rendering/Pipeline/Nodes/WorldRenderNode.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ViewReadbackUtils.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGResourcePool.h"
#include "Rendering/Core/RenderGraph/RGTransientPool.h"
#include "Rendering/Core/RenderGraph/RGUploadRing.h"
#include "Rendering/Materials/MaterialKeywordDerivation.h"
#include "Rendering/Materials/Shader/ShaderVariantKey.h"
#include "TestCameraEye.h"
#include "TestDeviceHelper.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/packing.hpp>
#include <gtest/gtest.h>

#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

using namespace GameEngine::Rendering;
using namespace GameEngine::Engine::Renderer;
namespace P = GameEngine::Engine::Renderer::Pipeline;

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

TEST(ContactShadowApplyGpuTests, ReadWorldPassViewStateMirrorsContactShadowGate)
{
    RenderServices services;
    const auto camId = services.Views().AllocateCamera("ContactShadowStateCam");
    const auto viewId = services.Views().AllocateView("ContactShadowStateView", camId);
    services.Views().SetViewWorldId(viewId, 77u);
    PostProcessSettings pp{};
    pp.AOIntensity = 0.0f;
    services.Views().SetViewPostProcessOverride(viewId, pp);

    const auto views = services.Views().GetViews();
    ASSERT_FALSE(views.empty());
    const ViewDesc& vd = views.front();

    // Without a ContactShadowReceiver and with AOIntensity == 0, AmbientOcclusion stays false.
    const auto before = P::Nodes::ReadWorldPassViewState(services, vd, MaterialKeyword::None, false);
    EXPECT_FALSE(before.AmbientOcclusion);

    // Syncing a ContactShadowReceiver for the view's world enables AmbientOcclusion so ge_gtao binds.
    auto& feature = services.EnsureFeature<ContactShadowFeature>();
    ContactShadowWorldSnapshot snap{};
    snap.HasReceiver = true;
    snap.Receiver.BoundsMinXZ = {-4.0f, -4.0f};
    snap.Receiver.BoundsMaxXZ = {4.0f, 4.0f};
    snap.Receiver.ReceiverY = 0.0f;
    snap.Receiver.MaxCasterGapY = 2.0f;
    snap.Receiver.TexelsPerMeter = 8.0f;
    feature.SyncWorld(services, 77u, snap);

    const auto after = P::Nodes::ReadWorldPassViewState(services, vd, MaterialKeyword::None, false);
    EXPECT_TRUE(after.AmbientOcclusion);
}

TEST(ContactShadowApplyGpuTests, AONodeAppliesContactShadowMapToPublishedGtaoTexture)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    RenderServices services;
    ASSERT_TRUE(services.Initialize(device.get()));
    {
        constexpr uint32_t kSize = 32u;
        constexpr uint64_t kWorldId = 55u;

        // Top-down orthographic camera at (0, 5, 0) looking straight down at (0, 0, 0) covering [-4, +4] in X and Z.
        const auto cameraId = services.Views().AllocateCamera("ContactShadowTopDown");
        CameraData camera{};
        const glm::mat4 viewMat = glm::lookAtLH(glm::vec3(0.0f, 5.0f, 0.0f), glm::vec3(0.0f, 0.0f, 0.0f),
                                                glm::vec3(0.0f, 0.0f, 1.0f));
        const glm::mat4 projMat = MakeOrthoReverseZLH(4.0f, 0.5f, 20.0f);
        camera.view = GameEngine::Mathematics::Matrix4x4(viewMat);
        camera.proj = GameEngine::Mathematics::Matrix4x4(projMat);
        camera.viewProj = GameEngine::Mathematics::Matrix4x4(projMat * viewMat);
        camera.cameraPos = GameEngine::Mathematics::Vector4(0.0f, 5.0f, 0.0f, 1.0f);
        services.Views().SetCameraData(cameraId, ::GameEngine::Tests::TestCameraWithEye(camera), {0.5f, 20.0f});

        const auto viewId = services.Views().AllocateView("ContactShadowView", cameraId);
        services.Views().SetViewWorldId(viewId, kWorldId);
        services.Views().SetViewRenderLayerMask(viewId, RenderLayerMask::Default());

        // Disable GTAO so ContactShadowApply runs standalone and writes (0,0,0,vis).
        PostProcessSettings pp{};
        pp.AOIntensity = 0.0f;
        services.Views().SetViewPostProcessOverride(viewId, pp);

        auto& feature = services.EnsureFeature<ContactShadowFeature>();
        ContactShadowWorldSnapshot snap{};
        snap.HasReceiver = true;
        snap.Receiver.BoundsMinXZ = {-4.0f, -4.0f};
        snap.Receiver.BoundsMaxXZ = {4.0f, 4.0f};
        snap.Receiver.ReceiverY = 0.0f;
        snap.Receiver.MaxCasterGapY = 2.0f;
        snap.Receiver.TexelsPerMeter = 16.0f;
        snap.Strength = 1.0f;
        snap.HeightTolerance = 0.35f;
        snap.EdgeFadeUV = 0.02f;
        ContactShadowFootprint caster{};
        caster.Center = {0.0f, 0.0f, 0.0f};
        caster.HalfExtents = {0.8f, 0.8f};
        caster.Height = 1.0f;
        caster.Opacity = 0.85f;
        caster.Softness = 0.1f;
        snap.StaticCasters.push_back(caster);
        feature.SyncWorld(services, kWorldId, snap);

        P::RenderPipelineNodeRegistry registry;
        ASSERT_TRUE(registry.Register("ViewParamsUpload",
                                      [] { return std::make_unique<P::Nodes::ViewParamsUploadNode>(); }, true));
        ASSERT_TRUE(registry.Register("AmbientOcclusion",
                                      [] { return std::make_unique<P::Nodes::AONode>(); }, true));

        P::RenderPipelineBlueprint blueprint;
        blueprint.pipelineName = "ContactShadowGpuTest";
        P::RenderPipelineBlueprint::Pass upload{};
        upload.id = "Params";
        upload.type = "ViewParamsUpload";
        upload.enabled = upload.perView = true;
        upload.passJson = R"({"buffer":"ViewParams"})";
        P::RenderPipelineBlueprint::Pass ao{};
        ao.id = "AO";
        ao.type = "AmbientOcclusion";
        ao.enabled = ao.perView = true;
        ao.passJson = R"({"quality":"high","temporal":false})";
        blueprint.passes = {upload, ao};
        blueprint.outputs.push_back({"AO", "View.GTAO"});

        P::RenderPipelineInstance pipeline(services, registry);
        pipeline.SetBlueprint(blueprint);

        // Flat floor plane at world y = 0 (distance 5m from camera at y = 5).
        const glm::vec4 clipFloor = projMat * viewMat * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
        const float rawFloorDepth = clipFloor.z / clipFloor.w;
        ASSERT_GT(rawFloorDepth, 0.0f);
        ASSERT_LT(rawFloorDepth, 1.0f);

        RenderGraph::RGResourcePool persistent(device.get());
        RenderGraph::RGTransientPool transient(device.get());
        RenderGraph::RGUploadRing ring(device.get(), 2, 262144);
        RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);

        frame.BeginFrame(1u);
        TextureDesc depthDesc{};
        depthDesc.width = kSize;
        depthDesc.height = kSize;
        depthDesc.depth = depthDesc.mipLevels = depthDesc.arrayLayers = depthDesc.sampleCount = 1u;
        depthDesc.format = static_cast<uint32_t>(TextureFormat::R32_FLOAT);
        depthDesc.usage = static_cast<uint32_t>(TextureUsage::TransferDst | TextureUsage::ShaderResource);
        const auto depthRg = frame.CreateTexture("FloorDepth", depthDesc);

        TextureDesc colorDesc = depthDesc;
        colorDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
        colorDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource);
        const auto colorRg = frame.CreateTexture("ColorDummy", colorDesc);

        const size_t rowAlign = std::max<size_t>(4u, device->GetCapabilities().textureCopyRowPitchAlignment);
        const size_t rowPitch = ((size_t(kSize) * sizeof(float) + rowAlign - 1u) / rowAlign) * rowAlign;
        const auto depthUpload = frame.AllocUpload(rowPitch * kSize, std::max<uint64_t>(rowAlign, 16u));
        ASSERT_TRUE(depthUpload.Valid());
        for (uint32_t y = 0; y < kSize; ++y)
        {
            auto* rowPtr = reinterpret_cast<float*>(static_cast<uint8_t*>(depthUpload.Ptr) + size_t(y) * rowPitch);
            for (uint32_t x = 0; x < kSize; ++x)
                rowPtr[x] = rawFloorDepth;
        }
        frame.AddPass(
            "UploadFloorDepth", PassPhase::kDefault,
            [depthRg](RenderGraph::RGPassBuilder& p) { p.Write(depthRg, RenderGraph::RGTextureWrite::CopyDst); },
            [depthUpload, depthRg, rowPitch](RenderGraph::RGContext& ctx) {
                ctx.Cmd->CopyBufferToTextureSubresource(depthUpload.Buffer, ctx.GetTexture(depthRg), 0u, 0u, kSize,
                                                        kSize, depthUpload.Offset, rowPitch, 1u, 0u, 0u, 0u,
                                                        ResourceState::CopyDest);
            });

        std::vector<P::ViewTargetsRG> targets{{viewId, colorRg, depthRg, {}}};
        pipeline.Declare(frame, targets, services.Views().GetViews());

        const auto aoOut = pipeline.GetOutputRG(viewId, "AO");
        ASSERT_TRUE(aoOut.IsValid()) << "AONode did not publish View.GTAO for ContactShadowReceiver";
        // BuildPassResourcesRG resolves targets->GTAO via frame.PhysicalTexture() during Declare,
        // before transient allocation, so the published texture must already be pool-backed.
        ASSERT_TRUE(frame.PhysicalTexture(aoOut).IsValid());

        auto ticket = RequestTextureReadbackRG(device.get(), frame, aoOut, "ContactShadowReadback");
        ASSERT_NE(ticket, nullptr);

        frame.Execute();
        OnFrameSubmittedReadbacksRG(frame, frame.SubmissionToken());
        device->WaitForIdle();

        ViewReadbackResult readback{};
        ASSERT_TRUE(ticket->TryGet(readback));
        ASSERT_EQ(readback.width, kSize);
        ASSERT_EQ(readback.height, kSize);
        ASSERT_EQ(readback.format, TextureFormat::R16G16B16A16_FLOAT);

        auto samplePixel = [&](uint32_t px, uint32_t py) -> glm::vec4 {
            const uint8_t* row = readback.pixels.data() + size_t(py) * size_t(kSize) * 8u;
            uint16_t h[4] = {};
            std::memcpy(h, row + size_t(px) * 8u, 8u);
            return glm::vec4(glm::unpackHalf1x16(h[0]), glm::unpackHalf1x16(h[1]), glm::unpackHalf1x16(h[2]),
                             glm::unpackHalf1x16(h[3]));
        };

        // Center pixel sits on the floor directly under the caster at (0, 0, 0) -> darkened contact shadow.
        const glm::vec4 center = samplePixel(kSize / 2u, kSize / 2u);
        EXPECT_NEAR(center.x, 0.0f, 1e-3f);
        EXPECT_NEAR(center.y, 0.0f, 1e-3f);
        EXPECT_NEAR(center.z, 0.0f, 1e-3f);
        EXPECT_LT(center.w, 0.35f) << "Expected contact shadow darkening at caster center";

        // Outer floor pixel (near (-3.5, 0, -3.5)) sits outside the caster footprint -> full visibility.
        const glm::vec4 corner = samplePixel(2u, 2u);
        EXPECT_GT(corner.w, 0.95f) << "Expected unoccluded floor outside caster footprint";
    }
    services.Shutdown();
    device->Shutdown();
}

TEST(ContactShadowApplyGpuTests, AONodeCompositesMultipleReceiversAndActiveGtao)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    RenderServices services;
    ASSERT_TRUE(services.Initialize(device.get()));
    {
        constexpr uint32_t kSize = 32u;
        constexpr uint64_t kWorldId = 56u;

        const auto cameraId = services.Views().AllocateCamera("MultiReceiverTopDown");
        CameraData camera{};
        const glm::mat4 viewMat = glm::lookAtLH(glm::vec3(0.0f, 6.0f, 0.0f), glm::vec3(0.0f, 0.0f, 0.0f),
                                                glm::vec3(0.0f, 0.0f, 1.0f));
        const glm::mat4 projMat = MakeOrthoReverseZLH(4.0f, 0.5f, 20.0f);
        camera.view = GameEngine::Mathematics::Matrix4x4(viewMat);
        camera.proj = GameEngine::Mathematics::Matrix4x4(projMat);
        camera.viewProj = GameEngine::Mathematics::Matrix4x4(projMat * viewMat);
        camera.cameraPos = GameEngine::Mathematics::Vector4(0.0f, 6.0f, 0.0f, 1.0f);
        services.Views().SetCameraData(cameraId, ::GameEngine::Tests::TestCameraWithEye(camera), {0.5f, 20.0f});

        const auto viewId = services.Views().AllocateView("MultiReceiverView", cameraId);
        services.Views().SetViewWorldId(viewId, kWorldId);
        services.Views().SetViewRenderLayerMask(viewId, RenderLayerMask::Default());

        // Enable GTAO so ContactShadowApply composites on top of active GTAO.
        PostProcessSettings pp{};
        pp.AOIntensity = 1.0f;
        pp.AORadius = 1.5f;
        services.Views().SetViewPostProcessOverride(viewId, pp);

        auto& feature = services.EnsureFeature<ContactShadowFeature>();
        ContactShadowWorldSnapshot snap{};
        snap.HasReceiver = true;

        ContactShadowReceiverEntry lowFloor{};
        lowFloor.EntityBits = 10u;
        lowFloor.Receiver.BoundsMinXZ = {-4.0f, -4.0f};
        lowFloor.Receiver.BoundsMaxXZ = {0.0f, 4.0f};
        lowFloor.Receiver.ReceiverY = 0.0f;
        lowFloor.Receiver.MaxCasterGapY = 1.5f;
        lowFloor.Receiver.TexelsPerMeter = 16.0f;
        lowFloor.Strength = 1.0f;
        lowFloor.HeightTolerance = 0.35f;
        lowFloor.EdgeFadeUV = 0.02f;

        ContactShadowReceiverEntry highDeck{};
        highDeck.EntityBits = 20u;
        highDeck.Receiver.BoundsMinXZ = {0.0f, -4.0f};
        highDeck.Receiver.BoundsMaxXZ = {4.0f, 4.0f};
        highDeck.Receiver.ReceiverY = 2.0f;
        highDeck.Receiver.MaxCasterGapY = 1.5f;
        highDeck.Receiver.TexelsPerMeter = 16.0f;
        highDeck.Strength = 1.0f;
        highDeck.HeightTolerance = 0.35f;
        highDeck.EdgeFadeUV = 0.02f;
        snap.Receivers = {lowFloor, highDeck};

        ContactShadowFootprint lowCaster{};
        lowCaster.Center = {-2.0f, 0.0f, 0.0f};
        lowCaster.HalfExtents = {0.75f, 0.75f};
        lowCaster.Height = 1.0f;
        lowCaster.Opacity = 0.85f;
        lowCaster.Softness = 0.1f;

        ContactShadowFootprint highCaster{};
        highCaster.Center = {2.0f, 2.0f, 0.0f};
        highCaster.HalfExtents = {0.75f, 0.75f};
        highCaster.Height = 1.0f;
        highCaster.Opacity = 0.85f;
        highCaster.Softness = 0.1f;
        snap.StaticCasters = {lowCaster, highCaster};

        feature.SyncWorld(services, kWorldId, snap);
        EXPECT_EQ(feature.GetReceiverCount(kWorldId), 2u);

        P::RenderPipelineNodeRegistry registry;
        ASSERT_TRUE(registry.Register("ViewParamsUpload",
                                      [] { return std::make_unique<P::Nodes::ViewParamsUploadNode>(); }, true));
        ASSERT_TRUE(registry.Register("AmbientOcclusion",
                                      [] { return std::make_unique<P::Nodes::AONode>(); }, true));

        P::RenderPipelineBlueprint blueprint;
        blueprint.pipelineName = "MultiReceiverContactShadowTest";
        P::RenderPipelineBlueprint::Pass upload{};
        upload.id = "Params";
        upload.type = "ViewParamsUpload";
        upload.enabled = upload.perView = true;
        upload.passJson = R"({"buffer":"ViewParams"})";
        P::RenderPipelineBlueprint::Pass ao{};
        ao.id = "AO";
        ao.type = "AmbientOcclusion";
        ao.enabled = ao.perView = true;
        ao.passJson = R"({"quality":"high","temporal":false})";
        blueprint.passes = {upload, ao};
        blueprint.outputs.push_back({"AO", "View.GTAO"});

        P::RenderPipelineInstance pipeline(services, registry);
        pipeline.SetBlueprint(blueprint);

        const glm::vec4 clipLow = projMat * viewMat * glm::vec4(-2.0f, 0.0f, 0.0f, 1.0f);
        const glm::vec4 clipHigh = projMat * viewMat * glm::vec4(2.0f, 2.0f, 0.0f, 1.0f);
        const float rawLowDepth = clipLow.z / clipLow.w;
        const float rawHighDepth = clipHigh.z / clipHigh.w;

        RenderGraph::RGResourcePool persistent(device.get());
        RenderGraph::RGTransientPool transient(device.get());
        RenderGraph::RGUploadRing ring(device.get(), 2, 262144);
        RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);

        frame.BeginFrame(1u);
        TextureDesc depthDesc{};
        depthDesc.width = kSize;
        depthDesc.height = kSize;
        depthDesc.depth = depthDesc.mipLevels = depthDesc.arrayLayers = depthDesc.sampleCount = 1u;
        depthDesc.format = static_cast<uint32_t>(TextureFormat::R32_FLOAT);
        depthDesc.usage = static_cast<uint32_t>(TextureUsage::TransferDst | TextureUsage::ShaderResource);
        const auto depthRg = frame.CreateTexture("TwoLevelDepth", depthDesc);

        TextureDesc colorDesc = depthDesc;
        colorDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
        colorDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource);
        const auto colorRg = frame.CreateTexture("ColorDummy", colorDesc);

        const size_t rowAlign = std::max<size_t>(4u, device->GetCapabilities().textureCopyRowPitchAlignment);
        const size_t rowPitch = ((size_t(kSize) * sizeof(float) + rowAlign - 1u) / rowAlign) * rowAlign;
        const auto depthUpload = frame.AllocUpload(rowPitch * kSize, std::max<uint64_t>(rowAlign, 16u));
        ASSERT_TRUE(depthUpload.Valid());
        for (uint32_t y = 0; y < kSize; ++y)
        {
            auto* rowPtr = reinterpret_cast<float*>(static_cast<uint8_t*>(depthUpload.Ptr) + size_t(y) * rowPitch);
            for (uint32_t x = 0; x < kSize; ++x)
                rowPtr[x] = (x < kSize / 2u) ? rawLowDepth : rawHighDepth;
        }
        frame.AddPass(
            "UploadTwoLevelDepth", PassPhase::kDefault,
            [depthRg](RenderGraph::RGPassBuilder& p) { p.Write(depthRg, RenderGraph::RGTextureWrite::CopyDst); },
            [depthUpload, depthRg, rowPitch](RenderGraph::RGContext& ctx) {
                ctx.Cmd->CopyBufferToTextureSubresource(depthUpload.Buffer, ctx.GetTexture(depthRg), 0u, 0u, kSize,
                                                        kSize, depthUpload.Offset, rowPitch, 1u, 0u, 0u, 0u,
                                                        ResourceState::CopyDest);
            });

        std::vector<P::ViewTargetsRG> targets{{viewId, colorRg, depthRg, {}}};
        pipeline.Declare(frame, targets, services.Views().GetViews());

        const auto aoOut = pipeline.GetOutputRG(viewId, "AO");
        ASSERT_TRUE(aoOut.IsValid());
        // BuildPassResourcesRG resolves targets->GTAO via frame.PhysicalTexture() during Declare,
        // before transient allocation, so the published texture must already be pool-backed.
        ASSERT_TRUE(frame.PhysicalTexture(aoOut).IsValid());

        auto ticket = RequestTextureReadbackRG(device.get(), frame, aoOut, "MultiReceiverReadback");
        ASSERT_NE(ticket, nullptr);

        frame.Execute();
        OnFrameSubmittedReadbacksRG(frame, frame.SubmissionToken());
        device->WaitForIdle();

        ViewReadbackResult readback{};
        ASSERT_TRUE(ticket->TryGet(readback));

        auto samplePixel = [&](uint32_t px, uint32_t py) -> glm::vec4 {
            const uint8_t* row = readback.pixels.data() + size_t(py) * size_t(kSize) * 8u;
            uint16_t h[4] = {};
            std::memcpy(h, row + size_t(px) * 8u, 8u);
            return glm::vec4(glm::unpackHalf1x16(h[0]), glm::unpackHalf1x16(h[1]), glm::unpackHalf1x16(h[2]),
                             glm::unpackHalf1x16(h[3]));
        };

        // Left half center (x = 8 -> world x = -2, y = 0) under lowCaster -> darkened + bent normal preserved.
        const glm::vec4 underLow = samplePixel(kSize / 4u, kSize / 2u);
        EXPECT_LT(underLow.w, 0.35f) << "Expected lowFloor contact shadow under (-2, 0, 0)";
        EXPECT_GT(glm::length(glm::vec3(underLow.x, underLow.y, underLow.z)), 0.5f)
            << "Expected active GTAO bent normal preserved";

        // Right half center (x = 24 -> world x = +2, y = 2) under highCaster -> darkened.
        const glm::vec4 underHigh = samplePixel((kSize * 3u) / 4u, kSize / 2u);
        EXPECT_LT(underHigh.w, 0.35f) << "Expected highDeck contact shadow under (+2, 2, 0)";

        // Open floor pixels away from both casters stay bright.
        const glm::vec4 openLow = samplePixel(2u, 2u);
        const glm::vec4 openHigh = samplePixel(kSize - 3u, 2u);
        EXPECT_GT(openLow.w, 0.85f);
        EXPECT_GT(openHigh.w, 0.85f);
    }
    services.Shutdown();
    device->Shutdown();
}
