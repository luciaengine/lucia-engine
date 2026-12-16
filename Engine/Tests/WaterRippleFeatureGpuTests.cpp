#include "Ocean/WaterRippleFeature.h"

#include "Engine/Rendering/RenderServices.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGResourcePool.h"
#include "Rendering/Core/RenderGraph/RGTransientPool.h"
#include "Rendering/Core/RenderGraph/RGUploadRing.h"
#include "TestDeviceHelper.h"

#include <gtest/gtest.h>

using namespace GameEngine;
using namespace GameEngine::Ocean;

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
