#include <gtest/gtest.h>

#include "Engine/Rendering/WorldDistanceField.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/PassPhase.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "TestDeviceHelper.h"

#include <array>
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
    // Maps ndc = (x, y, reverseZDepth, 1) -> world = (x * halfSpanXZ, depth * 20 - 5, y * halfSpanXZ).
    // Pixel y=0 -> ndc.y = +1 -> z = +halfSpanXZ; y=H-1 -> z = -halfSpanXZ.
    // Sky uses depth = 0.0 (early out); worldY = 0.0 uses depth = 0.25.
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
    td.debugName = "WdfTest.InputTex";
    const TextureHandle tex = device.CreateTexture(td);
    if (!tex.IsValid())
        return {};

    BufferDesc bd{};
    bd.size = byteSize;
    bd.usage = static_cast<uint32_t>(BufferUsage::TransferSrc);
    bd.memoryUsage = BufferMemoryUsage::Upload;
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

std::vector<Mathematics::Vector4> ReadbackRgba16fTexture(IDevice& device, RG::RGFrame& frame,
                                                          const RG::RGTexture rgTex, const uint32 width, const uint32 height)
{
    const TextureHandle phys = frame.PhysicalTexture(rgTex);
    const size_t bytes = static_cast<size_t>(width) * height * sizeof(uint16_t) * 4u;
    BufferDesc rbDesc{};
    rbDesc.size = bytes;
    rbDesc.usage = static_cast<uint32_t>(BufferUsage::TransferDst);
    rbDesc.memoryUsage = BufferMemoryUsage::Readback;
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

TEST(WorldDistanceFieldPolicy, ComputeCascadesSnapsOriginsAndDoublesVoxelSize)
{
    const Mathematics::Vector3 focus(1.13f, -2.38f, 4.91f);
    const auto cascades = ComputeWdfCascades(focus, 0.25f, 32u, 3u);
    ASSERT_EQ(cascades.size(), 3u);

    EXPECT_FLOAT_EQ(cascades[0].minAndVoxelSize.w, 0.25f);
    EXPECT_FLOAT_EQ(cascades[0].centerAndExtent.w, 4.0f);
    EXPECT_FLOAT_EQ(cascades[0].centerAndExtent.x, 1.25f);
    EXPECT_FLOAT_EQ(cascades[0].centerAndExtent.y, -2.50f);
    EXPECT_FLOAT_EQ(cascades[0].centerAndExtent.z, 5.00f);

    EXPECT_FLOAT_EQ(cascades[1].minAndVoxelSize.w, 0.50f);
    EXPECT_FLOAT_EQ(cascades[1].centerAndExtent.w, 8.0f);
    EXPECT_FLOAT_EQ(cascades[1].centerAndExtent.x, 1.0f);

    EXPECT_FLOAT_EQ(cascades[2].minAndVoxelSize.w, 1.0f);
    EXPECT_FLOAT_EQ(cascades[2].centerAndExtent.w, 16.0f);
    EXPECT_FLOAT_EQ(cascades[2].centerAndExtent.x, 1.0f);
    EXPECT_FLOAT_EQ(cascades[2].centerAndExtent.z, 5.0f);
}

TEST(WorldDistanceFieldTest, GpuUpdateEvaluatesSphereBoxCapsuleAndPlaneSdf)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    WorldDistanceFieldPass pass;
    ASSERT_TRUE(pass.Initialize(*device));

    constexpr uint32 kRes = 16u;
    constexpr float kMaxDist = 16.0f;
    const auto cascades = ComputeWdfCascades({0.0f, 0.0f, 0.0f}, 0.5f, kRes, 2u);
    const std::vector<WdfPrimitiveGPU> primitives{
        MakeWdfSphere({-2.0f, 0.0f, 0.0f}, 1.0f),
        MakeWdfBox({2.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}),
        MakeWdfCapsule({0.0f, 2.5f, 0.0f}, 0.5f, 1.0f),
        MakeWdfPlane({0.0f, -2.5f, 0.0f}, {0.0f, 1.0f, 0.0f}),
    };

    const size_t casBytes = cascades.size() * sizeof(WdfCascadeGPU);
    const size_t dfFloats = cascades.size() * kRes * kRes * kRes;
    BufferDesc casDesc{casBytes, static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferDst), BufferMemoryUsage::DeviceLocal};
    BufferDesc dfDesc{dfFloats * sizeof(float), static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferSrc), BufferMemoryUsage::Readback};
    dfDesc.flags = BufferCreateFlags::PersistentlyMapped;
    const BufferHandle casBuf = device->CreateBuffer(casDesc);
    const BufferHandle dfBuf = device->CreateBuffer(dfDesc);
    ASSERT_TRUE(casBuf.IsValid() && dfBuf.IsValid());

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 64u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);
    frame.BeginFrame(0);
    const RG::RGBuffer casRG = frame.ImportExternalBuffer("WdfUpdate.Cascades", casBuf, casDesc.size);
    const RG::RGBuffer dfRG = frame.ImportExternalBuffer("WdfUpdate.Buffer", dfBuf, dfDesc.size);
    ASSERT_TRUE(pass.DeclareUpdate(frame, cascades, primitives, kRes, kMaxDist, casRG, dfRG));
    frame.MarkOutput(dfRG);
    frame.Execute();
    device->WaitForIdle();

    std::vector<float> dists(dfFloats);
    void* p = device->MapBuffer(dfBuf);
    ASSERT_NE(p, nullptr);
    std::memcpy(dists.data(), p, dfDesc.size);
    device->UnmapBuffer(dfBuf);

    auto readVoxel = [&](uint32 c, uint32 x, uint32 y, uint32 z) -> float
    {
        return dists[c * (kRes * kRes * kRes) + z * (kRes * kRes) + y * kRes + x];
    };
    // Cascade 0: min = -4, voxel = 0.5 => voxel x=4 -> world -1.75 (inside sphere center (-2,0,0) r=1 -> d < 0).
    EXPECT_LT(readVoxel(0u, 4u, 8u, 8u), -0.5f);
    // Box center at (+2,0,0), halfExtent=1 => voxel (12,8,8) center=(2.25,0.25,0.25) -> deep inside box (d <= -0.5).
    EXPECT_LT(readVoxel(0u, 12u, 8u, 8u), -0.5f);
    // Box -X face is at x=1.0; open voxel (8,8,8) at (0.25,0.25,0.25) sits exactly 0.75m outside.
    EXPECT_NEAR(readVoxel(0u, 8u, 8u, 8u), 0.75f, 1e-3f);
    // Capsule at (0, 2.5, 0) r=0.5, halfH=1.0 -> voxel (8, 12, 8) at (0.25, 2.25, 0.25) sits inside (sqrt(0.125) - 0.5 < -0.1).
    EXPECT_LT(readVoxel(0u, 8u, 12u, 8u), -0.1f);
    // Cascade 1: min = -8, voxel = 1.0 => below plane y=-2.5 at voxel (8, 5, 8) center y=-2.5 (boundary ~0).
    EXPECT_NEAR(readVoxel(1u, 8u, 4u, 8u), -1.0f, 0.55f);

    pass.Shutdown();
    device->DestroyBuffer(dfBuf);
    device->DestroyBuffer(casBuf);
    device->Shutdown();
}

TEST(WorldDistanceFieldTest, GpuDfaoDarkensConcaveCornerAndBendsNormalAwayFromWall)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    WorldDistanceFieldPass pass;
    ASSERT_TRUE(pass.Initialize(*device));

    constexpr uint32 kRes = 32u;
    constexpr float kMaxDist = 12.0f;
    constexpr uint32 kWidth = 8u;
    constexpr uint32 kHeight = 8u;
    const auto cascades = ComputeWdfCascades({0.0f, 1.0f, 0.0f}, 0.25f, kRes, 2u);
    const std::vector<WdfPrimitiveGPU> primitives{
        MakeWdfBox({2.0f, 3.0f, 0.0f}, {1.0f, 3.0f, 6.0f}),
    };

    // Row 3 (y=3, ndc.y=+0.125, z=+1.0): all floor points (depth=0.25 -> worldY=0.0) except col 0 = sky (depth=0.0).
    // Col 1: x = -5.0 (open floor); Col 4: x = +0.75 * 8 / ... => x = -1 + 2*(x+0.5)/8:
    // x=1 -> ndc.x = -0.625 -> worldX = -5.0 (open);
    // x=4 -> ndc.x = +0.125 -> worldX = +1.0 (wall edge!); let's use x=3 -> ndc.x = -0.125 -> worldX = -1.0 -> NO wait:
    // make halfSpanXZ = 4.0:
    // x=0: sky (depth=0)
    // x=1: ndc.x = -0.625 -> worldX = -2.5 (3.5m left of wall x=1) -> OPEN
    // x=4: ndc.x = +0.125 -> worldX = +0.5 (0.5m left of wall face x=1.0) -> CORNER!
    std::vector<float> depthPixels(kWidth * kHeight, 0.25f);
    std::vector<Mathematics::Vector4> normalPixels(kWidth * kHeight, Mathematics::Vector4(0.0f, 1.0f, 0.0f, 0.0f));
    depthPixels[3u * kWidth + 0u] = 0.0f; // sky pixel at (0, 3)

    const TextureHandle depthTex = CreateAndUploadTexture2D(*device, kWidth, kHeight, TextureFormat::R32_FLOAT,
                                                            depthPixels.data(), depthPixels.size() * sizeof(float));
    const TextureHandle normalTex = CreateAndUploadTexture2D(*device, kWidth, kHeight, TextureFormat::R32G32B32A32_FLOAT,
                                                             normalPixels.data(), normalPixels.size() * sizeof(Mathematics::Vector4));
    ASSERT_TRUE(depthTex.IsValid() && normalTex.IsValid());

    const size_t casBytes = cascades.size() * sizeof(WdfCascadeGPU);
    const size_t dfBytes = cascades.size() * kRes * kRes * kRes * sizeof(float);
    BufferDesc casDesc{casBytes, static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferDst), BufferMemoryUsage::DeviceLocal};
    BufferDesc dfDesc{dfBytes, static_cast<uint32>(BufferUsage::Storage), BufferMemoryUsage::DeviceLocal};
    const BufferHandle casBuf = device->CreateBuffer(casDesc);
    const BufferHandle dfBuf = device->CreateBuffer(dfDesc);
    ASSERT_TRUE(casBuf.IsValid() && dfBuf.IsValid());

    WdfTraceParamsGPU params{};
    params.invViewProj = MakePlanarOrthoInverseViewProj(4.0f);
    params.originAndMaxDist = Mathematics::Vector4(0.0f, 1.0f, 0.0f, 3.0f);
    params.params = Mathematics::Vector4(static_cast<float>(kRes), static_cast<float>(cascades.size()), kMaxDist, 1.0f);

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 64u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);
    frame.BeginFrame(0);

    const RG::RGBuffer casRG = frame.ImportExternalBuffer("Dfao.Cascades", casBuf, casBytes);
    const RG::RGBuffer dfRG = frame.ImportExternalBuffer("Dfao.Buffer", dfBuf, dfBytes);
    const RG::RGTexture depthRG = frame.ImportExternalTexture("Dfao.Depth", depthTex, ResourceState::ShaderResource, TextureFormat::R32_FLOAT);
    const RG::RGTexture normalRG = frame.ImportExternalTexture("Dfao.Normal", normalTex, ResourceState::ShaderResource, TextureFormat::R32G32B32A32_FLOAT);
    TextureDesc outDesc{};
    outDesc.width = kWidth;
    outDesc.height = kHeight;
    outDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    outDesc.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource | TextureUsage::TransferSrc);
    const RG::RGTexture outDfaoRG = frame.CreateTexture("Dfao.Output", outDesc);
    frame.RequireTransferUsage(outDfaoRG, TextureUsage::TransferSrc);

    ASSERT_TRUE(pass.DeclareUpdate(frame, cascades, primitives, kRes, kMaxDist, casRG, dfRG));
    ASSERT_TRUE(pass.DeclareDFAO(frame, casRG, dfRG, depthRG, normalRG, params, kWidth, kHeight, outDfaoRG));
    frame.MarkOutput(outDfaoRG);
    frame.Execute();
    device->WaitForIdle();

    const auto results = ReadbackRgba16fTexture(*device, frame, outDfaoRG, kWidth, kHeight);
    const Mathematics::Vector4 sky = results[3u * kWidth + 0u];
    const Mathematics::Vector4 openFloor = results[3u * kWidth + 1u];
    const Mathematics::Vector4 cornerFloor = results[3u * kWidth + 4u];

    EXPECT_NEAR(sky.w, 1.0f, 1e-2f);
    EXPECT_GT(openFloor.w, 0.85f);
    EXPECT_LT(cornerFloor.w, openFloor.w - 0.15f);
    EXPECT_LT(cornerFloor.x, -0.08f); // bent normal points away from +X wall

    pass.Shutdown();
    device->DestroyBuffer(dfBuf);
    device->DestroyBuffer(casBuf);
    device->DestroyTexture(normalTex);
    device->DestroyTexture(depthTex);
    device->Shutdown();
}

TEST(WorldDistanceFieldTest, GpuSunFarShadowCastsSoftPenumbraBehindBlocker)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    WorldDistanceFieldPass pass;
    ASSERT_TRUE(pass.Initialize(*device));

    constexpr uint32 kRes = 32u;
    constexpr float kMaxDist = 12.0f;
    constexpr uint32 kWidth = 8u;
    constexpr uint32 kHeight = 8u;
    const auto cascades = ComputeWdfCascades({0.0f, 2.0f, 0.0f}, 0.25f, kRes, 2u);
    const std::vector<WdfPrimitiveGPU> primitives{
        MakeWdfSphere({-0.5f, 3.0f, 0.5f}, 1.5f),
    };

    // With halfSpanXZ = 4.0:
    // Row 3 (y=3 -> worldZ = +0.5):
    // Col 0 (x=0): sky (depth=0.0)
    // Col 3 (x=3 -> ndc.x = -0.125 -> worldX = -0.5): directly below sphere (-0.5, 3, 0.5) -> occluded
    // Col 5 (x=5 -> ndc.x = +0.375 -> worldX = +1.5 -> distance 2.0 from center = r + 0.5): penumbra grazing
    // Col 7 (x=7 -> ndc.x = +0.875 -> worldX = +3.5 -> far open): unoccluded
    std::vector<float> depthPixels(kWidth * kHeight, 0.25f);
    std::vector<Mathematics::Vector4> normalPixels(kWidth * kHeight, Mathematics::Vector4(0.0f, 1.0f, 0.0f, 0.0f));
    depthPixels[3u * kWidth + 0u] = 0.0f;

    const TextureHandle depthTex = CreateAndUploadTexture2D(*device, kWidth, kHeight, TextureFormat::R32_FLOAT,
                                                            depthPixels.data(), depthPixels.size() * sizeof(float));
    const TextureHandle normalTex = CreateAndUploadTexture2D(*device, kWidth, kHeight, TextureFormat::R32G32B32A32_FLOAT,
                                                             normalPixels.data(), normalPixels.size() * sizeof(Mathematics::Vector4));
    ASSERT_TRUE(depthTex.IsValid() && normalTex.IsValid());

    const size_t casBytes = cascades.size() * sizeof(WdfCascadeGPU);
    const size_t dfBytes = cascades.size() * kRes * kRes * kRes * sizeof(float);
    BufferDesc casDesc{casBytes, static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferDst), BufferMemoryUsage::DeviceLocal};
    BufferDesc dfDesc{dfBytes, static_cast<uint32>(BufferUsage::Storage), BufferMemoryUsage::DeviceLocal};
    const BufferHandle casBuf = device->CreateBuffer(casDesc);
    const BufferHandle dfBuf = device->CreateBuffer(dfDesc);
    ASSERT_TRUE(casBuf.IsValid() && dfBuf.IsValid());

    WdfSunShadowParamsGPU sunParams{};
    sunParams.invViewProj = MakePlanarOrthoInverseViewProj(4.0f);
    sunParams.sunDirAndTanAngle = Mathematics::Vector4(0.0f, 1.0f, 0.0f, 0.25f);
    sunParams.params = Mathematics::Vector4(static_cast<float>(kRes), static_cast<float>(cascades.size()), kMaxDist, 6.0f);

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 64u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);
    frame.BeginFrame(0);

    const RG::RGBuffer casRG = frame.ImportExternalBuffer("SunFar.Cascades", casBuf, casBytes);
    const RG::RGBuffer dfRG = frame.ImportExternalBuffer("SunFar.Buffer", dfBuf, dfBytes);
    const RG::RGTexture depthRG = frame.ImportExternalTexture("SunFar.Depth", depthTex, ResourceState::ShaderResource, TextureFormat::R32_FLOAT);
    const RG::RGTexture normalRG = frame.ImportExternalTexture("SunFar.Normal", normalTex, ResourceState::ShaderResource, TextureFormat::R32G32B32A32_FLOAT);
    TextureDesc outDesc{};
    outDesc.width = kWidth;
    outDesc.height = kHeight;
    outDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    outDesc.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource | TextureUsage::TransferSrc);
    const RG::RGTexture outShadowRG = frame.CreateTexture("SunFar.Output", outDesc);
    frame.RequireTransferUsage(outShadowRG, TextureUsage::TransferSrc);

    ASSERT_TRUE(pass.DeclareUpdate(frame, cascades, primitives, kRes, kMaxDist, casRG, dfRG));
    ASSERT_TRUE(pass.DeclareSunFarShadow(frame, casRG, dfRG, depthRG, normalRG, sunParams, kWidth, kHeight, outShadowRG));
    frame.MarkOutput(outShadowRG);
    frame.Execute();
    device->WaitForIdle();

    const auto results = ReadbackRgba16fTexture(*device, frame, outShadowRG, kWidth, kHeight);
    EXPECT_NEAR(results[3u * kWidth + 0u].x, 1.0f, 1e-2f); // sky
    EXPECT_LT(results[3u * kWidth + 3u].x, 0.10f);         // umbra under sphere
    EXPECT_GT(results[3u * kWidth + 5u].x, 0.15f);         // penumbra > umbra
    EXPECT_LT(results[3u * kWidth + 5u].x, 0.90f);         // penumbra < lit
    EXPECT_GT(results[3u * kWidth + 7u].x, 0.95f);         // lit open ground

    pass.Shutdown();
    device->DestroyBuffer(dfBuf);
    device->DestroyBuffer(casBuf);
    device->DestroyTexture(normalTex);
    device->DestroyTexture(depthTex);
    device->Shutdown();
}

TEST(WorldDistanceFieldTest, WorldDistanceFieldFeatureDeclaresClipmapAndDfaoThroughRenderGraph)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    constexpr uint32 kRes = 32u;
    constexpr uint32 kWidth = 8u;
    constexpr uint32 kHeight = 8u;
    constexpr uint64_t kWorldId = 7u;

    std::vector<float> depthPixels(kWidth * kHeight, 0.25f);
    depthPixels[3u * kWidth + 0u] = 0.0f;
    const TextureHandle depthTex = CreateAndUploadTexture2D(*device, kWidth, kHeight, TextureFormat::R32_FLOAT,
                                                            depthPixels.data(), depthPixels.size() * sizeof(float));
    ASSERT_TRUE(depthTex.IsValid());

    WorldDistanceFieldFeature feature;
    WorldDistanceFieldConfig cfg{};
    cfg.resolution = kRes;
    cfg.cascadeCount = 2u;
    cfg.baseVoxelSize = 0.25f;
    cfg.maxDistance = 12.0f;
    cfg.traceMaxDistance = 3.0f;
    cfg.coneBias = 1.0f;
    feature.SetWorldPrimitives(kWorldId, {MakeWdfBox({2.0f, 3.0f, 0.0f}, {1.0f, 3.0f, 6.0f})}, cfg);
    EXPECT_TRUE(feature.HasWorldData(kWorldId));

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 64u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);
    frame.BeginFrame(0);

    const RG::RGTexture depthRG =
        frame.ImportExternalTexture("WdfFeat.Depth", depthTex, ResourceState::ShaderResource, TextureFormat::R32_FLOAT);
    RG::RGTexture dfaoRG{};
    ASSERT_TRUE(feature.DeclareFrame(frame, *device, kWorldId, 0u, {0.0f, 1.0f, 0.0f},
                                     MakePlanarOrthoInverseViewProj(4.0f), {0.0f, 1.0f, 0.0f},
                                     depthRG, {}, kWidth, kHeight, &dfaoRG));
    EXPECT_EQ(feature.GetDispatchedFrameCount(), 1u);
    ASSERT_TRUE(dfaoRG.IsValid());

    frame.Execute();
    device->WaitForIdle();

    const auto results = ReadbackRgba16fTexture(*device, frame, dfaoRG, kWidth, kHeight);
    EXPECT_NEAR(results[3u * kWidth + 0u].w, 1.0f, 1e-2f); // sky AO
    EXPECT_GT(results[3u * kWidth + 1u].w, 0.85f); // open floor AO
    EXPECT_LT(results[3u * kWidth + 4u].w, results[3u * kWidth + 1u].w - 0.15f); // near wall more occluded

    feature.Shutdown();
    device->DestroyTexture(depthTex);
    device->Shutdown();
}
