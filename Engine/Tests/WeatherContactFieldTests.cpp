#include <gtest/gtest.h>

#include "Engine/Rendering/WeatherContactField.h"
#include "Engine/Weather/RainShelter.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/PassPhase.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "TestDeviceHelper.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Rendering;
using namespace GameEngine::Engine::Renderer;
namespace RG = GameEngine::Rendering::RenderGraph;

namespace
{

Mathematics::Matrix4x4 MakePlanarOrthoInverseViewProj(const float halfSpanXZ)
{
    Mathematics::Matrix4x4 m = Mathematics::Matrix4x4::Identity();
    float* d = m.Data();
    d[0] = halfSpanXZ;
    d[5] = 0.0f;
    d[6] = halfSpanXZ;
    d[9] = 20.0f;
    d[10] = 0.0f;
    d[13] = -5.0f;
    return m;
}

TextureHandle CreateAndUploadTexture2D(IDevice& device, const uint32 width, const uint32 height,
                                       const TextureFormat format, const void* data, const size_t byteSize)
{
    TextureDesc td{};
    td.width = width;
    td.height = height;
    td.mipLevels = 1u;
    td.arrayLayers = 1u;
    td.format = static_cast<uint32_t>(format);
    td.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
    td.debugName = "WeatherTest.Tex2D";
    const TextureHandle tex = device.CreateTexture(td);
    if (!tex.IsValid())
        return {};

    BufferDesc bd{byteSize, static_cast<uint32>(BufferUsage::TransferSrc), BufferMemoryUsage::Upload};
    const BufferHandle staging = device.CreateBuffer(bd);
    device.UpdateBuffer(staging, 0u, byteSize, data);

    auto cmd = device.CreateCommandList(IDevice::QueueType::Graphics);
    cmd->Begin();
    cmd->Barrier(ResourceBarrier::CreateTextureBarrier(tex, ResourceState::Undefined, ResourceState::CopyDest));
    cmd->CopyBufferToTextureSubresource(staging, tex, 0u, 0u, width, height, 0u);
    cmd->Barrier(ResourceBarrier::CreateTextureBarrier(tex, ResourceState::CopyDest, ResourceState::ShaderResource));
    cmd->End();
    device.ExecuteCommandLists({cmd.get()});
    device.WaitForIdle();
    device.DestroyBuffer(staging);
    return tex;
}

} // namespace

TEST(WeatherContactFieldPolicy, ComputeWindowSnapsGridAndReportsScrollDelta)
{
    const WeatherContactWindow w0 = ComputeWeatherContactWindow({-0.12f, 2.38f}, 0.25f, 32u, {0.0f, 0.0f}, false);
    // Snapped center = (0.0, 2.5), halfSpan = 4.0 => minXZ = (-4.0, -1.5)
    EXPECT_FLOAT_EQ(w0.minXZ.x, -4.0f);
    EXPECT_FLOAT_EQ(w0.minXZ.y, -1.5f);
    EXPECT_FLOAT_EQ(w0.scrollCells.x, 0.0f);
    EXPECT_FLOAT_EQ(w0.scrollCells.y, 0.0f);

    const WeatherContactWindow w1 = ComputeWeatherContactWindow({0.52f, 2.02f}, 0.25f, 32u, w0.minXZ, true);
    // Snapped center = (0.5, 2.0), halfSpan = 4.0 => minXZ = (-3.5, -2.0) => delta = (+2, -2) cells
    EXPECT_FLOAT_EQ(w1.minXZ.x, -3.5f);
    EXPECT_FLOAT_EQ(w1.minXZ.y, -2.0f);
    EXPECT_FLOAT_EQ(w1.scrollCells.x, 2.0f);
    EXPECT_FLOAT_EQ(w1.scrollCells.y, -2.0f);
}

TEST(WeatherContactFieldTest, GpuContactFieldPropagatesRipplesPersistsTrailsAndDecaysFoam)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    WeatherContactFieldPass pass;
    ASSERT_TRUE(pass.Initialize(*device));

    constexpr uint32 kRes = 32u;
    constexpr float kCellSize = 0.5f;
    const WeatherContactWindow win = ComputeWeatherContactWindow({0.0f, 0.0f}, kCellSize, kRes, {0.0f, 0.0f}, false);

    const size_t gridBytes = kRes * kRes * sizeof(Mathematics::Vector4);
    BufferDesc gridDesc{gridBytes, static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferSrc | BufferUsage::TransferDst),
                        BufferMemoryUsage::Readback};
    gridDesc.flags = BufferCreateFlags::PersistentlyMapped;
    const BufferHandle fieldA = device->CreateBuffer(gridDesc);
    const BufferHandle fieldB = device->CreateBuffer(gridDesc);
    ASSERT_TRUE(fieldA.IsValid() && fieldB.IsValid());

    const std::vector<Mathematics::Vector4> zeros(kRes * kRes, Mathematics::Vector4(0.0f, 0.0f, 0.0f, 0.0f));
    device->UpdateBuffer(fieldA, 0u, gridBytes, zeros.data());

    const std::vector<WeatherContactStampGPU> step0Stamps{
        MakeWeatherRippleStamp({0.0f, 0.0f}, 1.25f, 4.0f, 0.4f, 0.0f),
        MakeWeatherTrailStamp({-2.25f, 0.25f}, 1.25f, 0.9f, 0.0f, 0.0f),
        MakeWeatherFoamStamp({+2.75f, 0.25f}, 1.25f, 0.95f, 0.0f),
    };

    WeatherContactParamsGPU params{};
    params.gridOriginCellRes = Mathematics::Vector4(win.minXZ.x, win.minXZ.y, kCellSize, static_cast<float>(kRes));
    params.waveParams = Mathematics::Vector4(0.03f, 5.0f, 0.5f, 3.0f);
    params.decayParams = Mathematics::Vector4(0.2f, 4.0f, 0.0f, 0.0f); // foam decays 20x faster than trails
    params.scrollAndCounts = Mathematics::Vector4(0.0f, 0.0f, 0.0f, 2.0f);

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 64u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);

    for (uint32 step = 0u; step < 6u; ++step)
    {
        frame.BeginFrame(step);
        const BufferHandle srcBuf = (step % 2u == 0u) ? fieldA : fieldB;
        const BufferHandle dstBuf = (step % 2u == 0u) ? fieldB : fieldA;
        const RG::RGBuffer srcRG = frame.ImportExternalBuffer("WeatherField.Src", srcBuf, gridBytes);
        const RG::RGBuffer dstRG = frame.ImportExternalBuffer("WeatherField.Dst", dstBuf, gridBytes);
        const std::span<const WeatherContactStampGPU> stamps =
            (step == 0u) ? std::span<const WeatherContactStampGPU>(step0Stamps) : std::span<const WeatherContactStampGPU>{};
        ASSERT_TRUE(pass.DeclareFieldStep(frame, srcRG, dstRG, stamps, params));
        frame.MarkOutput(dstRG);
        frame.Execute();
        device->WaitForIdle();
    }

    std::vector<Mathematics::Vector4> cells(kRes * kRes);
    void* p = device->MapBuffer(fieldA); // step 5 wrote into fieldA
    ASSERT_NE(p, nullptr);
    std::memcpy(cells.data(), p, gridBytes);
    device->UnmapBuffer(fieldA);

    // 1. Wave propagation: ring cells 3 cells outward from center (gx=16, gz=16) receive nonzero wave energy.
    const float ringMag = std::abs(cells[16u * kRes + 19u].x) + std::abs(cells[16u * kRes + 19u].y);
    EXPECT_GT(ringMag, 0.01f);

    // 2. Trail at (-2.5, 0.0) -> gx=11, gz=16 stays strong, while foam at (+2.5, 0.0) -> gx=21, gz=16 decayed significantly faster.
    const float trailRemaining = cells[16u * kRes + 11u].z;
    const float foamRemaining = cells[16u * kRes + 21u].w;
    EXPECT_GT(trailRemaining, 0.55f);
    EXPECT_LT(foamRemaining, 0.55f);
    EXPECT_GT(trailRemaining, foamRemaining);

    pass.Shutdown();
    device->DestroyBuffer(fieldB);
    device->DestroyBuffer(fieldA);
    device->Shutdown();
}

TEST(WeatherContactFieldTest, GpuSplashesSpawnOnlyOnUpwardSurfacesAndAdvanceBallistically)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    WeatherContactFieldPass pass;
    ASSERT_TRUE(pass.Initialize(*device));

    constexpr uint32 kWidth = 8u;
    constexpr uint32 kHeight = 8u;
    constexpr uint32 kMaxSplashes = 64u;
    const std::vector<float> depthPixels(kWidth * kHeight, 0.25f); // worldY = 0.0 everywhere
    const std::vector<Mathematics::Vector4> floorNormals(kWidth * kHeight, Mathematics::Vector4(0.0f, 1.0f, 0.0f, 0.0f));
    const std::vector<Mathematics::Vector4> wallNormals(kWidth * kHeight, Mathematics::Vector4(1.0f, 0.0f, 0.0f, 0.0f));

    const TextureHandle depthTex = CreateAndUploadTexture2D(*device, kWidth, kHeight, TextureFormat::R32_FLOAT,
                                                            depthPixels.data(), depthPixels.size() * sizeof(float));
    const TextureHandle floorNormTex = CreateAndUploadTexture2D(*device, kWidth, kHeight, TextureFormat::R32G32B32A32_FLOAT,
                                                                floorNormals.data(), floorNormals.size() * sizeof(Mathematics::Vector4));
    const TextureHandle wallNormTex = CreateAndUploadTexture2D(*device, kWidth, kHeight, TextureFormat::R32G32B32A32_FLOAT,
                                                               wallNormals.data(), wallNormals.size() * sizeof(Mathematics::Vector4));
    ASSERT_TRUE(depthTex.IsValid() && floorNormTex.IsValid() && wallNormTex.IsValid());

    const size_t partBytes = kMaxSplashes * sizeof(WeatherSplashParticleGPU);
    BufferDesc partDesc{partBytes, static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferDst | BufferUsage::TransferSrc),
                        BufferMemoryUsage::Readback};
    partDesc.flags = BufferCreateFlags::PersistentlyMapped;
    const BufferHandle partBuf = device->CreateBuffer(partDesc);
    BufferDesc cntDesc{sizeof(WeatherCounterGPU), static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferDst | BufferUsage::TransferSrc),
                       BufferMemoryUsage::Readback};
    cntDesc.flags = BufferCreateFlags::PersistentlyMapped;
    const BufferHandle cntBuf = device->CreateBuffer(cntDesc);
    ASSERT_TRUE(partBuf.IsValid() && cntBuf.IsValid());

    const std::vector<WeatherSplashParticleGPU> emptyParticles(kMaxSplashes);
    device->UpdateBuffer(partBuf, 0u, partBytes, emptyParticles.data());

    RainSplashParamsGPU params{};
    params.invViewProj = MakePlanarOrthoInverseViewProj(4.0f);
    params.simParams = Mathematics::Vector4(0.03f, 9.8f, 1.0f, 0.5f);
    params.countsAndSeed = Mathematics::Vector4(static_cast<float>(kMaxSplashes), 1.0f, 0.5f, 0.1f);

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 64u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);

    // Run 1: vertical walls (normal.y = 0 < minUpNormal = 0.5) must spawn 0 splashes.
    frame.BeginFrame(0);
    {
        const RG::RGBuffer partRG = frame.ImportExternalBuffer("SplashWall.Part", partBuf, partBytes);
        const RG::RGBuffer cntRG = frame.ImportExternalBuffer("SplashWall.Cnt", cntBuf, sizeof(WeatherCounterGPU));
        const RG::RGTexture dRG = frame.ImportExternalTexture("SplashWall.Depth", depthTex, ResourceState::ShaderResource, TextureFormat::R32_FLOAT);
        const RG::RGTexture nRG = frame.ImportExternalTexture("SplashWall.Normal", wallNormTex, ResourceState::ShaderResource, TextureFormat::R32G32B32A32_FLOAT);
        ASSERT_TRUE(pass.DeclareSplashStep(frame, partRG, dRG, nRG, params, cntRG));
        frame.MarkOutput(cntRG);
        frame.Execute();
    }
    device->WaitForIdle();

    WeatherCounterGPU wallCounts{};
    std::memcpy(&wallCounts, device->MapBuffer(cntBuf), sizeof(wallCounts));
    device->UnmapBuffer(cntBuf);
    EXPECT_EQ(wallCounts.activeCount, 0u);
    EXPECT_EQ(wallCounts.secondaryCount, 0u);

    // Run 2: upward floor spawns active splashes and advances them ballistically on step 1.
    frame.BeginFrame(1);
    {
        const RG::RGBuffer partRG = frame.ImportExternalBuffer("SplashFloor.Part", partBuf, partBytes);
        const RG::RGBuffer cntRG = frame.ImportExternalBuffer("SplashFloor.Cnt", cntBuf, sizeof(WeatherCounterGPU));
        const RG::RGTexture dRG = frame.ImportExternalTexture("SplashFloor.Depth", depthTex, ResourceState::ShaderResource, TextureFormat::R32_FLOAT);
        const RG::RGTexture nRG = frame.ImportExternalTexture("SplashFloor.Normal", floorNormTex, ResourceState::ShaderResource, TextureFormat::R32G32B32A32_FLOAT);
        ASSERT_TRUE(pass.DeclareSplashStep(frame, partRG, dRG, nRG, params, cntRG));
        frame.MarkOutput(partRG);
        frame.MarkOutput(cntRG);
        frame.Execute();
    }
    device->WaitForIdle();

    WeatherCounterGPU floorCounts{};
    std::memcpy(&floorCounts, device->MapBuffer(cntBuf), sizeof(floorCounts));
    device->UnmapBuffer(cntBuf);
    EXPECT_EQ(floorCounts.activeCount, kMaxSplashes);
    EXPECT_EQ(floorCounts.secondaryCount, kMaxSplashes);

    frame.BeginFrame(2);
    {
        params.simParams.z = 0.0f; // prevent respawns so existing particles only advance
        const RG::RGBuffer partRG = frame.ImportExternalBuffer("SplashAdv.Part", partBuf, partBytes);
        const RG::RGBuffer cntRG = frame.ImportExternalBuffer("SplashAdv.Cnt", cntBuf, sizeof(WeatherCounterGPU));
        const RG::RGTexture dRG = frame.ImportExternalTexture("SplashAdv.Depth", depthTex, ResourceState::ShaderResource, TextureFormat::R32_FLOAT);
        const RG::RGTexture nRG = frame.ImportExternalTexture("SplashAdv.Normal", floorNormTex, ResourceState::ShaderResource, TextureFormat::R32G32B32A32_FLOAT);
        ASSERT_TRUE(pass.DeclareSplashStep(frame, partRG, dRG, nRG, params, cntRG));
        frame.MarkOutput(partRG);
        frame.Execute();
    }
    device->WaitForIdle();

    std::vector<WeatherSplashParticleGPU> advanced(kMaxSplashes);
    std::memcpy(advanced.data(), device->MapBuffer(partBuf), partBytes);
    device->UnmapBuffer(partBuf);
    EXPECT_GT(advanced[0].posAndAge.y, 0.01f); // launched upward off y=0.0 floor
    EXPECT_NEAR(advanced[0].posAndAge.w, 0.03f, 1e-4f);

    pass.Shutdown();
    device->DestroyBuffer(cntBuf);
    device->DestroyBuffer(partBuf);
    device->DestroyTexture(wallNormTex);
    device->DestroyTexture(floorNormTex);
    device->DestroyTexture(depthTex);
    device->Shutdown();
}

TEST(WeatherContactFieldTest, GpuOverhangDripsFormDetachFallUnderGravityAndImpactGround)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    WeatherContactFieldPass pass;
    ASSERT_TRUE(pass.Initialize(*device));

    constexpr uint32 kMaxDrips = 16u;
    const std::vector<WeatherDripEmitterGPU> emitters{
        {Mathematics::Vector4(1.0f, 3.0f, -1.0f, 0.0f), Mathematics::Vector4(4.0f, 0.0f, 0.0f, 0.0f)},
    };

    const size_t dripBytes = kMaxDrips * sizeof(WeatherDripParticleGPU);
    BufferDesc dDesc{dripBytes, static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferDst | BufferUsage::TransferSrc),
                     BufferMemoryUsage::Readback};
    dDesc.flags = BufferCreateFlags::PersistentlyMapped;
    const BufferHandle dripBuf = device->CreateBuffer(dDesc);
    BufferDesc cntDesc{sizeof(WeatherCounterGPU), static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferDst | BufferUsage::TransferSrc),
                       BufferMemoryUsage::Readback};
    cntDesc.flags = BufferCreateFlags::PersistentlyMapped;
    const BufferHandle cntBuf = device->CreateBuffer(cntDesc);
    ASSERT_TRUE(dripBuf.IsValid() && cntBuf.IsValid());

    const std::vector<WeatherDripParticleGPU> initDrips(kMaxDrips);
    device->UpdateBuffer(dripBuf, 0u, dripBytes, initDrips.data());

    RainDripParamsGPU params{};
    params.simParams = Mathematics::Vector4(0.10f, 9.8f, 0.0f, 1.0f);
    params.windAndCounts = Mathematics::Vector4(2.0f, 0.0f, 0.0f, static_cast<float>(kMaxDrips));
    params.emitterInfo = Mathematics::Vector4(1.0f, 0.0f, 3.0f, 0.0f);

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 64u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);

    uint32 maxFallingSeen = 0u;
    uint32 maxImpactedSeen = 0u;
    float maxPosXSeen = 1.0f;
    for (uint32 step = 0u; step < 12u; ++step)
    {
        frame.BeginFrame(step);
        params.emitterInfo.y = static_cast<float>(step);
        const RG::RGBuffer dRG = frame.ImportExternalBuffer("Drip.Part", dripBuf, dripBytes);
        const RG::RGBuffer cRG = frame.ImportExternalBuffer("Drip.Cnt", cntBuf, sizeof(WeatherCounterGPU));
        ASSERT_TRUE(pass.DeclareDripStep(frame, dRG, emitters, params, cRG));
        frame.MarkOutput(dRG);
        frame.MarkOutput(cRG);
        frame.Execute();
        device->WaitForIdle();

        WeatherCounterGPU counts{};
        std::memcpy(&counts, device->MapBuffer(cntBuf), sizeof(counts));
        device->UnmapBuffer(cntBuf);
        maxFallingSeen = std::max(maxFallingSeen, counts.secondaryCount);
        maxImpactedSeen = std::max(maxImpactedSeen, counts.impactedCount);

        std::vector<WeatherDripParticleGPU> stepDrips(kMaxDrips);
        std::memcpy(stepDrips.data(), device->MapBuffer(dripBuf), dripBytes);
        device->UnmapBuffer(dripBuf);
        maxPosXSeen = std::max(maxPosXSeen, stepDrips[0].posAndAge.x);
    }

    EXPECT_EQ(maxFallingSeen, kMaxDrips);
    EXPECT_EQ(maxImpactedSeen, kMaxDrips);
    EXPECT_GT(maxPosXSeen, 1.0f); // wind deflected falling drip toward +X before impact

    pass.Shutdown();
    device->DestroyBuffer(cntBuf);
    device->DestroyBuffer(dripBuf);
    device->Shutdown();
}

TEST(WeatherContactFieldTest, WeatherContactFeatureDeclaresFieldSplashesAndDrips)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    constexpr uint32 kWidth = 8u;
    constexpr uint32 kHeight = 8u;
    constexpr uint64_t kWorldId = 19u;

    const std::vector<float> depthPixels(kWidth * kHeight, 0.25f);
    const TextureHandle depthTex = CreateAndUploadTexture2D(*device, kWidth, kHeight, TextureFormat::R32_FLOAT,
                                                            depthPixels.data(), depthPixels.size() * sizeof(float));
    ASSERT_TRUE(depthTex.IsValid());

    WeatherContactFeature feature;
    WeatherContactWorldConfig cfg{};
    cfg.gridRes = 32u;
    cfg.cellSize = 0.25f;
    cfg.maxSplashes = 16u;
    cfg.maxDrips = 16u;
    cfg.windVel = {1.5f, 0.0f, 0.0f};
    feature.SetWorldConfig(kWorldId, cfg);
    feature.SetWorldStamps(kWorldId, {MakeWeatherRippleStamp({0.0f, 0.0f}, 1.0f, 2.0f)});
    feature.SetWorldDripEmitters(kWorldId, {
        {Mathematics::Vector4(1.0f, 3.0f, -1.0f, 0.0f), Mathematics::Vector4(4.0f, 0.0f, 0.0f, 0.0f)},
    });
    EXPECT_TRUE(feature.HasWorldData(kWorldId));

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 64u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);

    for (uint32 step = 0u; step < 2u; ++step)
    {
        frame.BeginFrame(step);
        const RG::RGTexture depthRG = frame.ImportExternalTexture(
            "WeatherFeat.Depth", depthTex, ResourceState::ShaderResource, TextureFormat::R32_FLOAT);
        WeatherContactFrameBuffers frameBufs{};
        ASSERT_TRUE(feature.DeclareFrame(frame, *device, kWorldId, 0u, {0.0f, 5.0f, 0.0f},
                                         MakePlanarOrthoInverseViewProj(4.0f), depthRG, {}, 0.9f, 0.05f, &frameBufs));
        EXPECT_TRUE(frameBufs.field.IsValid());
        EXPECT_TRUE(frameBufs.hasSplashes);
        EXPECT_TRUE(frameBufs.splashes.IsValid());
        EXPECT_EQ(frameBufs.maxSplashes, cfg.maxSplashes);
        EXPECT_TRUE(frameBufs.hasDrips);
        EXPECT_TRUE(frameBufs.drips.IsValid());
        EXPECT_EQ(frameBufs.maxDrips, cfg.maxDrips);
        frame.Execute();
        device->WaitForIdle();
    }
    EXPECT_EQ(feature.GetDispatchedFrameCount(), 2u);

    feature.Shutdown();
    device->DestroyTexture(depthTex);
    device->Shutdown();
}

TEST(WeatherContactFieldTest, ExtractOverhangDripEmittersFindsCanopyLipsAndSortsNearestFirst)
{
    Engine::RainShelterField shelters{};
    auto& map = shelters.Map;
    map.Footprint = Mathematics::Vector4(0.0f, 0.0f, 56.0f, 56.0f);
    map.Elevation = Mathematics::Vector4(0.0f, 0.01f, 0.0f, 0.0f);
    for (uint32 i = 0; i < Engine::kRainMapSize; ++i)
    {
        map.Columns[i] = static_cast<float>(i);
        map.Rows[i] = static_cast<float>(i);
    }

    auto setHeight = [&](uint32 x, uint32 z, float y)
    {
        const uint32 cell = z * Engine::kRainMapSize + x;
        const uint32 code = static_cast<uint32>(std::round(y / map.Elevation.y)) + 1u;
        const uint32 shift = 16u * (cell % 2u);
        map.Heights[cell / 2u] = (map.Heights[cell / 2u] & ~(0xFFFFu << shift)) | ((code & 0xFFFFu) << shift);
    };

    // Place a 3x3 canopy block at height 4.0 m around (10..12, 10..12) and a far block at (40, 40).
    for (uint32 z = 10u; z <= 12u; ++z)
        for (uint32 x = 10u; x <= 12u; ++x)
            setHeight(x, z, 4.0f);
    setHeight(40u, 40u, 5.0f);

    const Mathematics::Vector3 focus{11.5f, 1.5f, 11.5f};
    const auto emitters = ExtractOverhangDripEmitters(shelters, focus, 8u, 0.35f);
    ASSERT_EQ(emitters.size(), 8u);
    for (const auto& em : emitters)
    {
        // Only perimeter/lip cells of the 3x3 block (not interior cell (11,11)) should be picked first.
        EXPECT_NEAR(em.posAndRadius.y, 3.98f, 0.02f);
        EXPECT_LT(em.posAndRadius.x, 15.0f);
        EXPECT_LT(em.posAndRadius.z, 15.0f);
        EXPECT_GE(em.rateAndPhase.x, 0.25f);
        EXPECT_LE(em.rateAndPhase.x, 0.70f);
    }
}

TEST(WeatherContactFieldTest, WeatherParticlesShaderPackageLoads)
{
    ShaderPackage pkg{};
    std::string err;
    ASSERT_TRUE(LoadShaderPkg("Shaders/weather_particles.shaderpkg", ShaderSourceKind::SpirV, pkg, &err)) << err;
    EXPECT_TRUE(pkg.stageBytes.contains("vs"));
    EXPECT_TRUE(pkg.stageBytes.contains("fs"));
    EXPECT_FALSE(pkg.stageBytes.at("vs").empty());
    EXPECT_FALSE(pkg.stageBytes.at("fs").empty());
}
