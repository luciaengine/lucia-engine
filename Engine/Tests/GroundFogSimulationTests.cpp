#include <gtest/gtest.h>

#include "Engine/Rendering/GroundFogSimulation.h"
#include "Engine/Rendering/WorldDistanceField.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/PassPhase.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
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

float HalfToFloat(const uint16_t h)
{
    const uint32_t sign = static_cast<uint32_t>(h & 0x8000u) << 16u;
    const uint32_t exp = (h >> 10u) & 0x1Fu;
    const uint32_t mant = h & 0x03FFu;
    uint32_t bits = 0u;
    if (exp == 0u)
    {
        if (mant == 0u)
        {
            bits = sign;
        }
        else
        {
            uint32_t m = mant;
            int e = -14;
            while ((m & 0x0400u) == 0u)
            {
                m <<= 1u;
                --e;
            }
            m &= 0x03FFu;
            bits = sign | (static_cast<uint32_t>(e + 127) << 23u) | (m << 13u);
        }
    }
    else if (exp == 31u)
    {
        bits = sign | 0x7F800000u | (mant << 13u);
    }
    else
    {
        bits = sign | ((exp + 112u) << 23u) | (mant << 13u);
    }
    float out = 0.0f;
    std::memcpy(&out, &bits, sizeof(out));
    return out;
}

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

TextureHandle CreateAndUploadDepthTexture(IDevice& device, const uint32 width, const uint32 height,
                                          std::span<const float> depthPixels)
{
    TextureDesc td{};
    td.width = width;
    td.height = height;
    td.mipLevels = 1u;
    td.arrayLayers = 1u;
    td.format = static_cast<uint32_t>(TextureFormat::R32_FLOAT);
    td.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
    td.debugName = "GroundFogTest.Depth";
    const TextureHandle tex = device.CreateTexture(td);
    if (!tex.IsValid())
        return {};

    const size_t bytes = depthPixels.size() * sizeof(float);
    BufferDesc bd{bytes, static_cast<uint32>(BufferUsage::TransferSrc), BufferMemoryUsage::Upload};
    const BufferHandle staging = device.CreateBuffer(bd);
    device.UpdateBuffer(staging, 0u, bytes, depthPixels.data());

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

std::vector<Mathematics::Vector4> ReadbackRgba16fTexture(IDevice& device, RG::RGFrame& frame,
                                                          const RG::RGTexture rgTex, const uint32 width, const uint32 height)
{
    const TextureHandle phys = frame.PhysicalTexture(rgTex);
    const size_t bytes = static_cast<size_t>(width) * height * sizeof(uint16_t) * 4u;
    BufferDesc rbDesc{bytes, static_cast<uint32>(BufferUsage::TransferDst), BufferMemoryUsage::Readback};
    const BufferHandle rb = device.CreateBuffer(rbDesc);

    auto cmd = device.CreateCommandList(IDevice::QueueType::Graphics);
    cmd->Begin();
    cmd->Barrier(ResourceBarrier::CreateTextureBarrier(phys, ResourceState::UnorderedAccess, ResourceState::CopySource));
    cmd->CopyTextureToBuffer(phys, rb, width, height, 0u, 0u, 0u, 0u);
    cmd->Barrier(ResourceBarrier::CreateTextureBarrier(phys, ResourceState::CopySource, ResourceState::UnorderedAccess));
    cmd->End();
    device.ExecuteCommandLists({cmd.get()});
    device.WaitForIdle();

    std::vector<uint16_t> raw(static_cast<size_t>(width) * height * 4u);
    void* p = device.MapBuffer(rb);
    std::memcpy(raw.data(), p, bytes);
    device.UnmapBuffer(rb);
    device.DestroyBuffer(rb);

    std::vector<Mathematics::Vector4> out(static_cast<size_t>(width) * height);
    for (size_t i = 0; i < out.size(); ++i)
    {
        out[i] = Mathematics::Vector4(
            HalfToFloat(raw[i * 4u + 0u]),
            HalfToFloat(raw[i * 4u + 1u]),
            HalfToFloat(raw[i * 4u + 2u]),
            HalfToFloat(raw[i * 4u + 3u]));
    }
    return out;
}

} // namespace

TEST(GroundFogSimulationPolicy, ComputeWindowSnapsGridAndReportsScrollDelta)
{
    const GroundFogWindow w0 = ComputeGroundFogWindow({1.13f, -2.38f}, 0.5f, 32u, {0.0f, 0.0f}, false);
    // Snapped center = (1.0, -2.5), halfSpan = 8.0 => minXZ = (-7.0, -10.5)
    EXPECT_FLOAT_EQ(w0.minXZ.x, -7.0f);
    EXPECT_FLOAT_EQ(w0.minXZ.y, -10.5f);
    EXPECT_FLOAT_EQ(w0.scrollCells.x, 0.0f);
    EXPECT_FLOAT_EQ(w0.scrollCells.y, 0.0f);

    const GroundFogWindow w1 = ComputeGroundFogWindow({2.55f, -1.95f}, 0.5f, 32u, w0.minXZ, true);
    // Snapped center = (2.5, -2.0), halfSpan = 8.0 => minXZ = (-5.5, -10.0) => delta = (+3, +1) cells
    EXPECT_FLOAT_EQ(w1.minXZ.x, -5.5f);
    EXPECT_FLOAT_EQ(w1.minXZ.y, -10.0f);
    EXPECT_FLOAT_EQ(w1.scrollCells.x, 3.0f);
    EXPECT_FLOAT_EQ(w1.scrollCells.y, 1.0f);
}

TEST(GroundFogSimulationTest, GpuSimObstacleDivertsFlowAndForceCreatesPileUpAndSpongeDampsEdge)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    GroundFogSimulationPass pass;
    ASSERT_TRUE(pass.Initialize(*device));

    constexpr uint32 kRes = 32u;
    constexpr float kCellSize = 0.5f;
    constexpr float kBaseHeight = 0.8f;
    const GroundFogWindow win = ComputeGroundFogWindow({0.0f, 0.0f}, kCellSize, kRes, {0.0f, 0.0f}, false);

    std::vector<Mathematics::Vector4> initCells(kRes * kRes, Mathematics::Vector4(kBaseHeight, 0.0f, 0.0f, 1.0f));
    initCells[16u * kRes + 1u].x = 4.0f; // boundary spike inside sponge border

    const size_t gridBytes = initCells.size() * sizeof(Mathematics::Vector4);
    BufferDesc gridDesc{gridBytes, static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferSrc | BufferUsage::TransferDst),
                        BufferMemoryUsage::Readback};
    gridDesc.flags = BufferCreateFlags::PersistentlyMapped;
    const BufferHandle gridA = device->CreateBuffer(gridDesc);
    const BufferHandle gridB = device->CreateBuffer(gridDesc);
    ASSERT_TRUE(gridA.IsValid() && gridB.IsValid());
    device->UpdateBuffer(gridA, 0u, gridBytes, initCells.data());

    const std::vector<GroundFogForceGPU> forces{
        MakeGroundFogObstacle({-3.0f, 0.0f}, 1.5f),
        MakeGroundFogWake({2.0f, 0.0f}, 2.0f, {6.0f, 0.0f}, 8.0f, 1.0f),
    };

    GroundFogSimParamsGPU simParams{};
    simParams.gridOriginCellRes = Mathematics::Vector4(win.minXZ.x, win.minXZ.y, kCellSize, static_cast<float>(kRes));
    simParams.simTimings = Mathematics::Vector4(0.05f, 4.0f, 0.5f, kBaseHeight);
    simParams.windAndRestore = Mathematics::Vector4(0.0f, 0.0f, 0.1f, 4.0f);
    simParams.scrollAndCounts = Mathematics::Vector4(0.0f, 0.0f, static_cast<float>(forces.size()), 12.0f);
    simParams.extra = Mathematics::Vector4(5.0f, 0.0f, 0.0f, 0.0f);

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 64u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);

    for (uint32 step = 0u; step < 6u; ++step)
    {
        frame.BeginFrame(step);
        const BufferHandle srcBuf = (step % 2u == 0u) ? gridA : gridB;
        const BufferHandle dstBuf = (step % 2u == 0u) ? gridB : gridA;
        const RG::RGBuffer srcRG = frame.ImportExternalBuffer("GroundFog.Src", srcBuf, gridBytes);
        const RG::RGBuffer dstRG = frame.ImportExternalBuffer("GroundFog.Dst", dstBuf, gridBytes);
        ASSERT_TRUE(pass.DeclareStep(frame, srcRG, dstRG, forces, simParams));
        frame.MarkOutput(dstRG);
        frame.Execute();
    }
    device->WaitForIdle();

    std::vector<Mathematics::Vector4> finalCells(kRes * kRes);
    void* p = device->MapBuffer(gridA); // 6 steps => dst on step 5 is gridA
    ASSERT_NE(p, nullptr);
    std::memcpy(finalCells.data(), p, gridBytes);
    device->UnmapBuffer(gridA);

    // 1. Solid obstacle center cell (10, 16) at (-2.75, +0.25) is cleared out.
    EXPECT_LT(finalCells[16u * kRes + 10u].x, 0.05f);

    // 2. Wake front piles up downwind in gx in [21..25], gz=16 and carries +X momentum.
    float maxAheadH = 0.0f;
    float maxWakeVx = 0.0f;
    for (uint32 gx = 20u; gx <= 26u; ++gx)
    {
        maxAheadH = std::max(maxAheadH, finalCells[16u * kRes + gx].x);
        maxWakeVx = std::max(maxWakeVx, finalCells[16u * kRes + gx].y);
    }
    EXPECT_GT(maxAheadH, kBaseHeight + 0.05f);
    EXPECT_GT(maxWakeVx, 0.5f);

    // 3. Edge sponge zone at (1, 16) damped initial spike (4.0) strongly toward kBaseHeight (0.8).
    EXPECT_LT(finalCells[16u * kRes + 1u].x, 1.5f);

    pass.Shutdown();
    device->DestroyBuffer(gridB);
    device->DestroyBuffer(gridA);
    device->Shutdown();
}

TEST(GroundFogSimulationTest, GpuMarchAndFilterProduceAttenuatedFogPreservingDepthEdges)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    GroundFogSimulationPass pass;
    ASSERT_TRUE(pass.Initialize(*device));

    constexpr uint32 kRes = 16u;
    constexpr float kCellSize = 1.0f;
    constexpr float kBaseHeight = 2.0f;
    constexpr uint32 kWidth = 8u;
    constexpr uint32 kHeight = 8u;
    const GroundFogWindow win = ComputeGroundFogWindow({0.0f, 0.0f}, kCellSize, kRes, {0.0f, 0.0f}, false);

    std::vector<Mathematics::Vector4> cells(kRes * kRes, Mathematics::Vector4(kBaseHeight, 0.0f, 0.0f, 1.0f));
    const size_t gridBytes = cells.size() * sizeof(Mathematics::Vector4);
    BufferDesc gridDesc{gridBytes, static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferDst), BufferMemoryUsage::DeviceLocal};
    const BufferHandle gridA = device->CreateBuffer(gridDesc);
    const BufferHandle gridB = device->CreateBuffer(gridDesc);
    ASSERT_TRUE(gridA.IsValid() && gridB.IsValid());
    device->UpdateBuffer(gridA, 0u, gridBytes, cells.data());

    // Left half (x < 4): foreground platform at y = 5.0 (depth = 0.50), strictly above fogTopY = 2.0.
    // Right half (x >= 4): ground floor at y = 0.0 (depth = 0.25), deep inside 2m fog layer.
    std::vector<float> depthPixels(kWidth * kHeight, 0.25f);
    for (uint32 y = 0u; y < kHeight; ++y)
        for (uint32 x = 0u; x < kWidth / 2u; ++x)
            depthPixels[y * kWidth + x] = 0.50f;
    const TextureHandle depthTex = CreateAndUploadDepthTexture(*device, kWidth, kHeight, depthPixels);
    ASSERT_TRUE(depthTex.IsValid());

    GroundFogSimParamsGPU simParams{};
    simParams.gridOriginCellRes = Mathematics::Vector4(win.minXZ.x, win.minXZ.y, kCellSize, static_cast<float>(kRes));
    simParams.simTimings = Mathematics::Vector4(0.016f, 0.0f, 1.0f, kBaseHeight);
    simParams.windAndRestore = Mathematics::Vector4(0.0f, 0.0f, 0.0f, 2.0f);
    simParams.scrollAndCounts = Mathematics::Vector4(0.0f, 0.0f, 0.0f, 5.0f);
    simParams.extra = Mathematics::Vector4(4.0f, 0.0f, 0.0f, 0.0f);

    GroundFogMarchParamsGPU marchParams{};
    marchParams.invViewProj = MakePlanarOrthoInverseViewProj(6.0f);
    marchParams.camPosAndGroundY = Mathematics::Vector4(0.0f, 8.0f, 0.0f, 0.0f);
    marchParams.gridOriginCellRes = simParams.gridOriginCellRes;
    marchParams.sunDirAndPhaseG = Mathematics::Vector4(0.0f, 1.0f, 0.0f, 0.4f);
    marchParams.fogColorAndExt = Mathematics::Vector4(0.6f, 0.7f, 0.8f, 0.35f);
    marchParams.sunColorAndMaxDist = Mathematics::Vector4(1.0f, 0.95f, 0.85f, 32.0f);

    GroundFogFilterParamsGPU filterParams{};
    filterParams.params = Mathematics::Vector4(0.02f, 1.0f, 0.0f, 0.0f);

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 64u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);
    frame.BeginFrame(0);

    const RG::RGBuffer srcRG = frame.ImportExternalBuffer("FogPipe.Src", gridA, gridBytes);
    const RG::RGBuffer dstRG = frame.ImportExternalBuffer("FogPipe.Dst", gridB, gridBytes);
    const RG::RGTexture depthRG = frame.ImportExternalTexture("FogPipe.Depth", depthTex, ResourceState::ShaderResource, TextureFormat::R32_FLOAT);

    TextureDesc fogOutDesc{};
    fogOutDesc.width = kWidth;
    fogOutDesc.height = kHeight;
    fogOutDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    fogOutDesc.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource | TextureUsage::TransferSrc);
    const RG::RGTexture rawFogRG = frame.CreateTexture("FogPipe.Raw", fogOutDesc);
    const RG::RGTexture filteredFogRG = frame.CreateTexture("FogPipe.Filtered", fogOutDesc);
    frame.RequireTransferUsage(rawFogRG, TextureUsage::TransferSrc);
    frame.RequireTransferUsage(filteredFogRG, TextureUsage::TransferSrc);

    ASSERT_TRUE(pass.DeclareStep(frame, srcRG, dstRG, {}, simParams));
    ASSERT_TRUE(pass.DeclareMarch(frame, dstRG, depthRG, marchParams, kWidth, kHeight, rawFogRG));
    ASSERT_TRUE(pass.DeclareFilter(frame, rawFogRG, depthRG, filterParams, kWidth, kHeight, filteredFogRG));
    frame.MarkOutput(filteredFogRG);
    frame.Execute();
    device->WaitForIdle();

    const auto filtered = ReadbackRgba16fTexture(*device, frame, filteredFogRG, kWidth, kHeight);
    const Mathematics::Vector4 aboveEdge = filtered[3u * kWidth + 3u];
    const Mathematics::Vector4 inFogEdge = filtered[3u * kWidth + 4u];
    const Mathematics::Vector4 inFogDeep = filtered[3u * kWidth + 6u];

    // Above-fog foreground pixel has ~1.0 transmittance and near-zero scatter, preserved across sharp depth edge.
    EXPECT_GT(aboveEdge.w, 0.98f);
    EXPECT_LT(aboveEdge.x, 0.02f);

    // Ground pixel below fog surface has significant extinction and positive in-scatter.
    EXPECT_LT(inFogDeep.w, 0.70f);
    EXPECT_GT(inFogDeep.x, 0.05f);
    EXPECT_LT(inFogEdge.w, 0.75f);

    pass.Shutdown();
    device->DestroyTexture(depthTex);
    device->DestroyBuffer(gridB);
    device->DestroyBuffer(gridA);
    device->Shutdown();
}

TEST(GroundFogSimulationTest, GroundFogFeatureDeclaresPingPongStepMarchAndFilter)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    constexpr uint32 kWidth = 8u;
    constexpr uint32 kHeight = 8u;
    constexpr uint64_t kWorldId = 11u;

    std::vector<float> depthPixels(kWidth * kHeight, 0.25f);
    for (uint32 y = 0u; y < kHeight; ++y)
    {
        for (uint32 x = 0u; x < kWidth / 2u; ++x)
            depthPixels[y * kWidth + x] = 0.50f;
    }
    const TextureHandle depthTex = CreateAndUploadDepthTexture(*device, kWidth, kHeight, depthPixels);
    ASSERT_TRUE(depthTex.IsValid());

    GroundFogFeature feature;
    GroundFogWorldConfig cfg{};
    cfg.gridRes = 32u;
    cfg.cellSize = 0.5f;
    cfg.baseHeight = 1.5f;
    cfg.maxHeight = 4.0f;
    cfg.extinction = 0.35f;
    cfg.maxDist = 32.0f;
    feature.SetWorldConfig(kWorldId, cfg);
    feature.SetWorldForces(kWorldId, {MakeGroundFogWake({0.0f, 0.0f}, 2.0f, {1.0f, 0.0f}, 0.5f)});
    EXPECT_TRUE(feature.HasWorldData(kWorldId));

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 64u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);

    RG::RGTexture filteredFogRG{};
    for (uint32 step = 0u; step < 2u; ++step)
    {
        frame.BeginFrame(step);
        const RG::RGTexture depthRG = frame.ImportExternalTexture(
            "FogFeat.Depth", depthTex, ResourceState::ShaderResource, TextureFormat::R32_FLOAT);
        ASSERT_TRUE(feature.DeclareFrame(frame, *device, kWorldId, 0u, {0.0f, 8.0f, 0.0f},
                                         MakePlanarOrthoInverseViewProj(6.0f), {0.0f, 1.0f, 0.0f},
                                         depthRG, kWidth, kHeight, 0.016f, &filteredFogRG));
        frame.Execute();
        device->WaitForIdle();
    }
    EXPECT_EQ(feature.GetDispatchedFrameCount(), 2u);
    ASSERT_TRUE(filteredFogRG.IsValid());

    const auto filtered = ReadbackRgba16fTexture(*device, frame, filteredFogRG, kWidth, kHeight);
    EXPECT_GT(filtered[3u * kWidth + 3u].w, 0.98f); // above fog foreground
    EXPECT_LT(filtered[3u * kWidth + 6u].w, 0.75f); // attenuated in fog

    feature.Shutdown();
    device->DestroyTexture(depthTex);
    device->Shutdown();
}

TEST(GroundFogSimulationTest, GroundFogClearsInsideWdfObstacleAndPreservesOutside)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    constexpr uint32 kRes = 32u;
    constexpr uint64_t kWorldId = 55u;
    constexpr float kCell = 0.5f;
    constexpr float kBaseH = 2.0f;
    const size_t cellCount = static_cast<size_t>(kRes) * kRes;
    const size_t gridBytes = cellCount * sizeof(Mathematics::Vector4);

    std::vector<Mathematics::Vector4> init(cellCount, {kBaseH, 0.0f, 0.0f, 1.0f});
    BufferDesc bDesc{gridBytes,
                     static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferDst | BufferUsage::TransferSrc),
                     BufferMemoryUsage::DeviceLocal};
    const BufferHandle gridA = device->CreateBuffer(bDesc);
    const BufferHandle gridB = device->CreateBuffer(bDesc);
    ASSERT_TRUE(gridA.IsValid() && gridB.IsValid());

    const BufferHandle stage = device->CreateUploadBuffer(gridBytes);
    ASSERT_TRUE(stage.IsValid());
    if (void* ptr = device->MapBuffer(stage))
    {
        std::memcpy(ptr, init.data(), gridBytes);
        device->UnmapBuffer(stage);
    }
    auto cmd = device->CreateCommandList(IDevice::QueueType::Graphics);
    cmd->Begin();
    cmd->CopyBuffer(stage, gridA, gridBytes, 0u, 0u);
    cmd->End();
    device->ExecuteCommandLists({cmd.get()});
    device->WaitForIdle();
    device->DestroyBuffer(stage);

    WorldDistanceFieldFeature wdf;
    WorldDistanceFieldConfig wdfCfg{};
    wdfCfg.resolution = 24u;
    wdfCfg.cascadeCount = 1u;
    wdfCfg.baseVoxelSize = 0.5f;
    wdfCfg.maxDistance = 12.0f;
    wdf.SetWorldPrimitives(kWorldId, {MakeWdfBox({0.0f, 1.5f, 0.0f}, {2.0f, 2.0f, 2.0f})}, wdfCfg);

    GroundFogSimulationPass fogPass;
    ASSERT_TRUE(fogPass.Initialize(*device));

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 128u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);
    frame.BeginFrame(0);
    const WdfViewClipmapRG clipmap = wdf.EnsureViewClipmap(frame, *device, kWorldId, 0u, {0.0f, 1.0f, 0.0f}, 24.0f);
    ASSERT_TRUE(clipmap.IsValid());

    const RG::RGBuffer aRG = frame.ImportExternalBuffer("FogWdf.A", gridA, gridBytes);
    const RG::RGBuffer bRG = frame.ImportExternalBuffer("FogWdf.B", gridB, gridBytes);
    GroundFogSimParamsGPU sim{};
    sim.gridOriginCellRes = {-8.0f, -8.0f, kCell, static_cast<float>(kRes)};
    sim.simTimings = {0.016f, 4.0f, 0.5f, kBaseH};
    sim.windAndRestore = {0.0f, 0.0f, 0.0f, 1.0f};
    sim.scrollAndCounts = {0.0f, 0.0f, 0.0f, 8.0f};
    sim.extra = {4.0f, 0.0f, 0.0f, 0.0f};
    ASSERT_TRUE(fogPass.DeclareStep(frame, aRG, bRG, {}, sim, &clipmap));
    frame.Execute();
    device->WaitForIdle();

    const BufferHandle rb = device->CreateReadbackBuffer(gridBytes);
    auto rdCmd = device->CreateCommandList(IDevice::QueueType::Graphics);
    rdCmd->Begin();
    rdCmd->CopyBuffer(gridB, rb, gridBytes, 0u, 0u);
    rdCmd->End();
    device->ExecuteCommandLists({rdCmd.get()});
    device->WaitForIdle();

    std::vector<Mathematics::Vector4> out(cellCount);
    if (void* ptr = device->MapBuffer(rb))
    {
        std::memcpy(out.data(), ptr, gridBytes);
        device->UnmapBuffer(rb);
    }
    // Cell (16, 16) is at world XZ = (0.25, 0.25), deep inside the WDF box -> cleared to 0.
    EXPECT_LT(out[16u * kRes + 16u].x, 0.05f);
    // Cell (4, 4) is at world XZ = (-5.75, -5.75), well outside the box -> stays near baseHeight.
    EXPECT_GT(out[4u * kRes + 4u].x, 1.5f);

    device->DestroyBuffer(rb);
    fogPass.Shutdown();
    wdf.Shutdown();
    device->DestroyBuffer(gridB);
    device->DestroyBuffer(gridA);
    device->Shutdown();
}
