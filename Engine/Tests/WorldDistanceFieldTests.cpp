#include <gtest/gtest.h>

#include "Assets/MeshGeometryUtils.h"
#include "Components/Rendering/GaussianSplatRenderer.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECSModules/Rendering/Systems/WorldDistanceFieldSystem.h"
#include "Engine/Rendering/Systems/GaussianSplatExtractionSystem.h"
#include "Engine/Rendering/WorldDistanceField.h"
#include "GaussianSplatting/SplatCloud.h"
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

std::vector<uint32_t> ReadbackR32UintTexture(IDevice& device, RG::RGFrame& frame,
                                             const RG::RGTexture rgTex, const uint32 width, const uint32 height)
{
    const TextureHandle phys = frame.PhysicalTexture(rgTex);
    const size_t bytes = static_cast<size_t>(width) * height * sizeof(uint32_t);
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

    std::vector<uint32_t> out(static_cast<size_t>(width) * height);
    void* p = device.MapBuffer(rb);
    std::memcpy(out.data(), p, bytes);
    device.UnmapBuffer(rb);
    device.DestroyBuffer(rb);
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
    const size_t dfBytes = WdfDistanceBufferBytes(cascades.size(), kRes);
    BufferDesc casDesc{casBytes, static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferDst), BufferMemoryUsage::DeviceLocal};
    BufferDesc dfDesc{dfBytes, static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferSrc), BufferMemoryUsage::Readback};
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

    std::vector<uint16_t> distsHalf(cascades.size() * kRes * kRes * kRes);
    void* p = device->MapBuffer(dfBuf);
    ASSERT_NE(p, nullptr);
    std::memcpy(distsHalf.data(), p, dfDesc.size);
    device->UnmapBuffer(dfBuf);

    auto halfToFloat = [](uint16_t h) -> float
    {
        const uint32_t sign = (h >> 15) & 1u, exp = (h >> 10) & 0x1fu, man = h & 0x3ffu;
        const float mag = (exp == 0u) ? std::ldexp(static_cast<float>(man), -24)
                                      : std::ldexp(static_cast<float>(man | 0x400u), static_cast<int>(exp) - 25);
        return sign ? -mag : mag;
    };
    auto readVoxel = [&](uint32 c, uint32 x, uint32 y, uint32 z) -> float
    {
        return halfToFloat(distsHalf[c * (kRes * kRes * kRes) + z * (kRes * kRes) + y * kRes + x]);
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
    const size_t dfBytes = WdfDistanceBufferBytes(cascades.size(), kRes);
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
    const size_t dfBytes = WdfDistanceBufferBytes(cascades.size(), kRes);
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

TEST(WorldDistanceFieldTest, GpuSunShadowReconstructsDepthNormalsOnTiltedSurfaceWithoutNormalMap)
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
    // Blocker sits above and slightly -X of the tilted slope; without normal reconstruction,
    // a hardcoded +Y normal would bias straight into the slope instead of off the tilted surface.
    const std::vector<WdfPrimitiveGPU> primitives{
        MakeWdfSphere({-0.5f, 3.0f, 0.5f}, 1.5f),
    };

    std::vector<float> depthPixels(kWidth * kHeight, 0.25f);
    for (uint32 y = 0u; y < kHeight; ++y)
    {
        for (uint32 x = 0u; x < kWidth; ++x)
        {
            // Gently tilted plane in X so reconstructed normal has a non-zero X component.
            depthPixels[y * kWidth + x] = 0.22f + 0.01f * static_cast<float>(x);
        }
    }
    depthPixels[3u * kWidth + 0u] = 0.0f; // sky pixel

    // Zero-length sentinel normal triggers depth-based normal reconstruction.
    std::vector<Mathematics::Vector4> normalPixels(kWidth * kHeight, Mathematics::Vector4(0.0f, 0.0f, 0.0f, 0.0f));
    const TextureHandle depthTex = CreateAndUploadTexture2D(*device, kWidth, kHeight, TextureFormat::R32_FLOAT,
                                                            depthPixels.data(), depthPixels.size() * sizeof(float));
    const TextureHandle normalTex = CreateAndUploadTexture2D(*device, kWidth, kHeight, TextureFormat::R32G32B32A32_FLOAT,
                                                             normalPixels.data(), normalPixels.size() * sizeof(Mathematics::Vector4));
    ASSERT_TRUE(depthTex.IsValid() && normalTex.IsValid());

    const size_t casBytes = cascades.size() * sizeof(WdfCascadeGPU);
    const size_t dfBytes = WdfDistanceBufferBytes(cascades.size(), kRes);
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

    const RG::RGBuffer casRG = frame.ImportExternalBuffer("TiltSun.Cascades", casBuf, casBytes);
    const RG::RGBuffer dfRG = frame.ImportExternalBuffer("TiltSun.Buffer", dfBuf, dfBytes);
    const RG::RGTexture depthRG = frame.ImportExternalTexture("TiltSun.Depth", depthTex, ResourceState::ShaderResource, TextureFormat::R32_FLOAT);
    const RG::RGTexture normalRG = frame.ImportExternalTexture("TiltSun.Normal", normalTex, ResourceState::ShaderResource, TextureFormat::R32G32B32A32_FLOAT);
    TextureDesc outDesc{};
    outDesc.width = kWidth;
    outDesc.height = kHeight;
    outDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    outDesc.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource | TextureUsage::TransferSrc);
    const RG::RGTexture outShadowRG = frame.CreateTexture("TiltSun.Output", outDesc);
    frame.RequireTransferUsage(outShadowRG, TextureUsage::TransferSrc);

    ASSERT_TRUE(pass.DeclareUpdate(frame, cascades, primitives, kRes, kMaxDist, casRG, dfRG));
    ASSERT_TRUE(pass.DeclareSunFarShadow(frame, casRG, dfRG, depthRG, normalRG, sunParams, kWidth, kHeight, outShadowRG));
    frame.MarkOutput(outShadowRG);
    frame.Execute();
    device->WaitForIdle();

    const auto results = ReadbackRgba16fTexture(*device, frame, outShadowRG, kWidth, kHeight);
    EXPECT_NEAR(results[3u * kWidth + 0u].x, 1.0f, 1e-2f); // sky
    EXPECT_LT(results[3u * kWidth + 3u].x, 0.15f);         // umbra under sphere
    EXPECT_GT(results[3u * kWidth + 7u].x, 0.90f);         // open slope lit

    pass.Shutdown();
    device->DestroyBuffer(dfBuf);
    device->DestroyBuffer(casBuf);
    device->DestroyTexture(normalTex);
    device->DestroyTexture(depthTex);
    device->Shutdown();
}

TEST(WorldDistanceFieldTest, GpuDeclareSunShadowMaskPacksReceiverAndCombinesExistingMask)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";
    if (!device->IsTextureFormatSupported(
            TextureFormat::R32_UINT,
            static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource)))
        GTEST_SKIP() << "R32_UINT storage image unsupported";

    constexpr uint32 kWidth = 8u;
    constexpr uint32 kHeight = 8u;
    constexpr uint64_t kWorldId = 19u;

    std::vector<float> depthPixels(kWidth * kHeight, 0.25f);
    depthPixels[3u * kWidth + 0u] = 0.0f; // sky pixel
    const TextureHandle depthTex = CreateAndUploadTexture2D(*device, kWidth, kHeight, TextureFormat::R32_FLOAT,
                                                            depthPixels.data(), depthPixels.size() * sizeof(float));
    ASSERT_TRUE(depthTex.IsValid());

    // Pre-existing contact shadow mask occludes pixel (7, 3) to 64/255 while leaving others lit.
    auto packDepth = [](float d, uint32_t v) -> uint32_t {
        uint32_t bits = 0u;
        std::memcpy(&bits, &d, sizeof(bits));
        return (bits & 0xffffff00u) | (v & 255u);
    };
    std::vector<uint32_t> existingPixels(kWidth * kHeight, packDepth(0.25f, 255u));
    existingPixels[3u * kWidth + 7u] = packDepth(0.25f, 64u);
    const TextureHandle existingTex = CreateAndUploadTexture2D(*device, kWidth, kHeight, TextureFormat::R32_UINT,
                                                               existingPixels.data(), existingPixels.size() * sizeof(uint32_t));
    ASSERT_TRUE(existingTex.IsValid());

    WorldDistanceFieldFeature feature;
    WorldDistanceFieldConfig cfg{};
    cfg.resolution = 32u;
    cfg.cascadeCount = 2u;
    cfg.baseVoxelSize = 0.25f;
    cfg.maxDistance = 12.0f;
    feature.SetWorldPrimitives(kWorldId, {MakeWdfSphere({-0.5f, 3.0f, 0.5f}, 1.5f)}, cfg);

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 64u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);

    // First pass: standalone mask (no existing contact shadow mask).
    frame.BeginFrame(0);
    const RG::RGTexture depthRG0 =
        frame.ImportExternalTexture("WdfMask0.Depth", depthTex, ResourceState::ShaderResource, TextureFormat::R32_FLOAT);
    const RG::RGTexture maskRG0 = feature.DeclareSunShadowMask(
        frame, *device, kWorldId, 0u, {0.0f, 2.0f, 0.0f}, MakePlanarOrthoInverseViewProj(4.0f),
        {0.0f, 1.0f, 0.0f}, 0.25f, 6.0f, depthRG0);
    ASSERT_TRUE(maskRG0.IsValid());
    frame.RequireTransferUsage(maskRG0, TextureUsage::TransferSrc);
    frame.MarkOutput(maskRG0);
    frame.Execute();
    device->WaitForIdle();

    const auto standalone = ReadbackR32UintTexture(*device, frame, maskRG0, kWidth, kHeight);
    EXPECT_EQ(standalone[3u * kWidth + 0u], 0u); // sky packed as 0
    uint32_t expectedDepthTop = 0u;
    const float groundDepth = 0.25f;
    std::memcpy(&expectedDepthTop, &groundDepth, sizeof(expectedDepthTop));
    expectedDepthTop &= 0xffffff00u;
    EXPECT_EQ(standalone[3u * kWidth + 3u] & 0xffffff00u, expectedDepthTop);
    EXPECT_LT(standalone[3u * kWidth + 3u] & 255u, 32u);  // umbra under sphere
    EXPECT_GT(standalone[3u * kWidth + 7u] & 255u, 240u); // open ground lit

    // Second pass: combine with existing R32_UINT mask via min.
    frame.BeginFrame(1);
    const RG::RGTexture depthRG1 =
        frame.ImportExternalTexture("WdfMask1.Depth", depthTex, ResourceState::ShaderResource, TextureFormat::R32_FLOAT);
    const RG::RGTexture existingRG1 =
        frame.ImportExternalTexture("WdfMask1.Existing", existingTex, ResourceState::ShaderResource, TextureFormat::R32_UINT);
    const RG::RGTexture maskRG1 = feature.DeclareSunShadowMask(
        frame, *device, kWorldId, 1u, {0.0f, 2.0f, 0.0f}, MakePlanarOrthoInverseViewProj(4.0f),
        {0.0f, 1.0f, 0.0f}, 0.25f, 6.0f, depthRG1, existingRG1);
    ASSERT_TRUE(maskRG1.IsValid());
    frame.RequireTransferUsage(maskRG1, TextureUsage::TransferSrc);
    frame.MarkOutput(maskRG1);
    frame.Execute();
    device->WaitForIdle();

    const auto combined = ReadbackR32UintTexture(*device, frame, maskRG1, kWidth, kHeight);
    EXPECT_LT(combined[3u * kWidth + 3u] & 255u, 32u);    // WDF umbra preserved
    EXPECT_EQ(combined[3u * kWidth + 7u] & 255u, 64u);    // existing contact shadow preserved via min

    feature.Shutdown();
    device->DestroyTexture(existingTex);
    device->DestroyTexture(depthTex);
    device->Shutdown();
}

TEST(WorldDistanceFieldTest, WorldDistanceFieldSystemExtractsMeshesAndSplatsOnlyEligibleCasters)
{
    ECS::World world;

    // Regular shadow-casting mesh -> included as box.
    const ECS::EntityHandle meshEnt = world.CreateEntity();
    Components::WorldTransform meshWt{};
    meshWt.Position = Mathematics::WorldPosition(3.0, 2.0, -1.0);
    Components::MeshRenderer mr{};
    mr.shadowCasting = Components::ShadowCasting::On;
    Components::LocalBounds bounds{};
    bounds.Box.center = {0.0f, 0.0f, 0.0f};
    bounds.Box.halfExtents = {1.0f, 2.0f, 1.0f};
    bounds.CastShadows = true;
    world.AddComponentImmediate(meshEnt, meshWt);
    world.AddComponentImmediate(meshEnt, mr);
    world.AddComponentImmediate(meshEnt, bounds);

    // ShadowsOnly proxy box -> skipped.
    const ECS::EntityHandle proxyEnt = world.CreateEntity();
    Components::MeshRenderer proxyMr = mr;
    proxyMr.shadowCasting = Components::ShadowCasting::ShadowsOnly;
    world.AddComponentImmediate(proxyEnt, meshWt);
    world.AddComponentImmediate(proxyEnt, proxyMr);
    world.AddComponentImmediate(proxyEnt, bounds);

    // Huge flat ground plane -> skipped to prevent self-shadowing.
    const ECS::EntityHandle groundEnt = world.CreateEntity();
    Components::LocalBounds groundBounds{};
    groundBounds.Box.center = {0.0f, 0.0f, 0.0f};
    groundBounds.Box.halfExtents = {50.0f, 0.02f, 50.0f};
    groundBounds.CastShadows = true;
    world.AddComponentImmediate(groundEnt, Components::WorldTransform{});
    world.AddComponentImmediate(groundEnt, mr);
    world.AddComponentImmediate(groundEnt, groundBounds);

    // Gaussian splat column -> extracted as smooth capsule/sphere primitives.
    const ECS::EntityHandle splatEnt = world.CreateEntity();
    Components::GaussianSplatRenderer splat{};
    splat.Visible = true;
    Components::WorldTransform splatWt{};
    splatWt.Position = Mathematics::WorldPosition(-4.0, 0.0, 2.0);
    world.AddComponentImmediate(splatEnt, splat);
    world.AddComponentImmediate(splatEnt, splatWt);

    auto cloud = std::make_shared<GaussianSplatting::SplatCloud>();
    // Flat ground-layer meadow grid at y = 0.0 must be filtered out so it never self-shadows.
    for (int gz = -8; gz <= 8; ++gz)
    {
        for (int gx = -8; gx <= 8; ++gx)
        {
            GaussianSplatting::SplatGaussian g{};
            g.Position = {0.35f * static_cast<float>(gx), 0.0f, 0.35f * static_cast<float>(gz)};
            g.Scale = {0.2f, 0.035f, 0.2f};
            g.Opacity = 0.95f;
            cloud->Splats.push_back(g);
        }
    }
    for (int iy = 0; iy < 6; ++iy)
    {
        GaussianSplatting::SplatGaussian s{};
        s.Position = {0.0f, 0.35f + 0.3f * static_cast<float>(iy), 0.0f};
        s.Scale = {0.2f, 0.2f, 0.2f};
        s.Opacity = 0.9f;
        cloud->Splats.push_back(s);
    }
    GaussianSplatExtractionSystem::SetEntityCloudOverride(world.GetWorldId(), splatEnt.Bits(), cloud, nullptr);

    const std::vector<WdfPrimitiveGPU> prims = WorldDistanceFieldSystem::ExtractWorldPrimitives(world);
    GaussianSplatExtractionSystem::ClearEntityRegionTable(world.GetWorldId(), splatEnt.Bits());

    ASSERT_GE(prims.size(), 2u);
    bool sawMeshBox = false;
    bool sawSmoothSplat = false;
    for (const WdfPrimitiveGPU& p : prims)
    {
        if (std::abs(p.centerAndType.x - 3.0f) < 1e-3f && std::abs(p.centerAndType.y - 2.0f) < 1e-3f)
            sawMeshBox = true;
        if (std::abs(p.centerAndType.x - (-4.0f)) < 0.5f && p.blendAndFlags.x > 0.0f)
            sawSmoothSplat = true;
        EXPECT_FALSE(p.centerAndType.y < 0.25f && std::max(p.extentAndParam.x, p.extentAndParam.z) > 1.5f);
    }
    EXPECT_TRUE(sawMeshBox);
    EXPECT_TRUE(sawSmoothSplat);
    // Only the mesh box + splat primitive(s), never the ShadowsOnly proxy or flat ground plane.
    for (const WdfPrimitiveGPU& p : prims)
        EXPECT_LT(p.extentAndParam.x, 20.0f);
}

TEST(WorldDistanceFieldTest, GpuDfaoCompositeCombinesWithBaseAoAndReusesSharedClipmap)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";
    if (!device->IsTextureFormatSupported(
            TextureFormat::R32_UINT,
            static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource)))
        GTEST_SKIP() << "R32_UINT storage image unsupported";

    constexpr uint32 kWidth = 8u;
    constexpr uint32 kHeight = 8u;
    constexpr uint64_t kWorldId = 31u;

    std::vector<float> depthPixels(kWidth * kHeight, 0.25f);
    depthPixels[3u * kWidth + 0u] = 0.0f; // sky
    const TextureHandle depthTex = CreateAndUploadTexture2D(*device, kWidth, kHeight, TextureFormat::R32_FLOAT,
                                                            depthPixels.data(), depthPixels.size() * sizeof(float));
    ASSERT_TRUE(depthTex.IsValid());

    WorldDistanceFieldFeature feature;
    WorldDistanceFieldConfig cfg{};
    cfg.resolution = 32u;
    cfg.cascadeCount = 2u;
    cfg.baseVoxelSize = 0.25f;
    cfg.maxDistance = 12.0f;
    feature.SetWorldPrimitives(kWorldId, {MakeWdfBox({2.0f, 3.0f, 0.0f}, {1.0f, 3.0f, 6.0f})}, cfg);

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 64u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);
    frame.BeginFrame(0);

    const RG::RGTexture depthRG =
        frame.ImportExternalTexture("WdfShared.Depth", depthTex, ResourceState::ShaderResource, TextureFormat::R32_FLOAT);
    const Mathematics::Matrix4x4 invVP = MakePlanarOrthoInverseViewProj(4.0f);

    const RG::RGTexture dfaoOut = feature.DeclareDfaoOverlay(
        frame, *device, kWorldId, 0u, {0.0f, 1.0f, 0.0f}, invVP, depthRG, {}, 1.0f, 12.0f, kWidth, kHeight);
    ASSERT_TRUE(dfaoOut.IsValid());
    // View.GTAO is resolved via RGFrame::PhysicalTexture during BuildPassResourcesRG before Execute.
    EXPECT_TRUE(frame.PhysicalTexture(dfaoOut).IsValid());
    const RG::RGTexture maskOut = feature.DeclareSunShadowMask(
        frame, *device, kWorldId, 0u, {0.0f, 1.0f, 0.0f}, invVP, {0.0f, 1.0f, 0.0f}, 0.1f, 12.0f, depthRG);
    ASSERT_TRUE(maskOut.IsValid());
    EXPECT_EQ(feature.GetClipmapBuildCount(), 1u); // shared clipmap built once per (frame, world, view)
    EXPECT_TRUE(feature.FindViewClipmap(frame, kWorldId, 0u).IsValid());

    frame.RequireTransferUsage(dfaoOut, TextureUsage::TransferSrc);
    frame.MarkOutput(dfaoOut);
    frame.Execute();
    device->WaitForIdle();

    const auto results = ReadbackRgba16fTexture(*device, frame, dfaoOut, kWidth, kHeight);
    EXPECT_NEAR(results[3u * kWidth + 0u].w, 1.0f, 1e-2f);
    EXPECT_GT(results[3u * kWidth + 1u].w, 0.85f);
    EXPECT_LT(results[3u * kWidth + 4u].w, results[3u * kWidth + 1u].w - 0.10f);

    feature.Shutdown();
    device->DestroyTexture(depthTex);
    device->Shutdown();
}

TEST(WorldDistanceFieldTest, GpuUpdateStampsBakedMeshSdfHollowArch)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    WorldDistanceFieldPass pass;
    ASSERT_TRUE(pass.Initialize(*device));

    auto appendBox = [](Mesh& m, const Mathematics::Vector3& mn, const Mathematics::Vector3& mx)
    {
        const uint32 base = static_cast<uint32>(m.Vertices.size());
        const Mathematics::Vector3 corners[8] = {
            {mn.x, mn.y, mn.z}, {mx.x, mn.y, mn.z}, {mx.x, mx.y, mn.z}, {mn.x, mx.y, mn.z},
            {mn.x, mn.y, mx.z}, {mx.x, mn.y, mx.z}, {mx.x, mx.y, mx.z}, {mn.x, mx.y, mx.z}};
        for (const auto& c : corners)
        {
            Vertex v{};
            v.Position[0] = c.x;
            v.Position[1] = c.y;
            v.Position[2] = c.z;
            m.Vertices.push_back(v);
        }
        const uint32 faces[36] = {
            0,2,1, 0,3,2,  4,5,6, 4,6,7,  0,1,5, 0,5,4,
            2,3,7, 2,7,6,  0,4,7, 0,7,3,  1,2,6, 1,6,5};
        for (uint32 idx : faces)
            m.Indices.push_back(base + idx);
    };

    // Hollow arch: left pillar, right pillar, and top lintel leaving doorway [-0.8..0.8, 0..2.0] open.
    Mesh arch{};
    appendBox(arch, {-2.0f, 0.0f, -0.6f}, {-0.8f, 3.0f, 0.6f});
    appendBox(arch, { 0.8f, 0.0f, -0.6f}, { 2.0f, 3.0f, 0.6f});
    appendBox(arch, {-2.0f, 2.0f, -0.6f}, { 2.0f, 3.0f, 0.6f});

    const MeshDistanceFieldGrid grid = MeshGeometryUtils::BakeMeshDistanceField(arch, 16u, 0.12f);
    ASSERT_FALSE(grid.Distances.empty());
    const Mathematics::Vector3 center = (grid.MinBounds + grid.MaxBounds) * 0.5f;
    const Mathematics::Vector3 halfExt = (grid.MaxBounds - grid.MinBounds) * 0.5f;
    const std::vector<WdfPrimitiveGPU> prims{
        MakeWdfMeshSdf(center, halfExt, Mathematics::Quaternion::Identity(), 0u, grid.DimX, 1.0f, 0.0f)};

    constexpr uint32 kRes = 32u;
    const auto cascades = ComputeWdfCascades({0.0f, 1.5f, 0.0f}, 0.16f, kRes, 1u);
    const size_t casBytes = cascades.size() * sizeof(WdfCascadeGPU);
    const size_t dfBytes = WdfDistanceBufferBytes(1u, kRes);
    BufferDesc casDesc{casBytes, static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferDst), BufferMemoryUsage::DeviceLocal};
    BufferDesc dfDesc{dfBytes, static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferSrc), BufferMemoryUsage::DeviceLocal};
    const BufferHandle casBuf = device->CreateBuffer(casDesc);
    const BufferHandle dfBuf = device->CreateBuffer(dfDesc);
    ASSERT_TRUE(casBuf.IsValid() && dfBuf.IsValid());

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 256u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);
    frame.BeginFrame(0);
    const RG::RGBuffer casRG = frame.ImportExternalBuffer("Arch.Cas", casBuf, casBytes);
    const RG::RGBuffer dfRG = frame.ImportExternalBuffer("Arch.DF", dfBuf, dfBytes);
    ASSERT_TRUE(pass.DeclareUpdate(frame, cascades, prims, kRes, 10.0f, casRG, dfRG, grid.Distances));
    frame.Execute();
    device->WaitForIdle();

    BufferDesc rbDesc{dfBytes, static_cast<uint32>(BufferUsage::TransferDst), BufferMemoryUsage::Readback};
    const BufferHandle rb = device->CreateBuffer(rbDesc);
    auto cmd = device->CreateCommandList(IDevice::QueueType::Graphics);
    cmd->Begin();
    cmd->CopyBuffer(dfBuf, rb, dfBytes, 0u, 0u);
    cmd->End();
    device->ExecuteCommandLists({cmd.get()});
    device->WaitForIdle();
    std::vector<uint16_t> sdfHalf(static_cast<size_t>(kRes) * kRes * kRes);
    void* p = device->MapBuffer(rb);
    std::memcpy(sdfHalf.data(), p, dfBytes);
    device->UnmapBuffer(rb);

    auto halfToFloat = [](uint16_t h) -> float
    {
        const uint32_t sign = (h >> 15) & 1u, exp = (h >> 10) & 0x1fu, man = h & 0x3ffu;
        const float mag = (exp == 0u) ? std::ldexp(static_cast<float>(man), -24)
                                      : std::ldexp(static_cast<float>(man | 0x400u), static_cast<int>(exp) - 25);
        return sign ? -mag : mag;
    };
    auto sampleNearest = [&](const Mathematics::Vector3& wp)
    {
        const auto& c = cascades[0];
        const int gx = std::clamp(static_cast<int>((wp.x - c.minAndVoxelSize.x) / c.minAndVoxelSize.w), 0, static_cast<int>(kRes - 1u));
        const int gy = std::clamp(static_cast<int>((wp.y - c.minAndVoxelSize.y) / c.minAndVoxelSize.w), 0, static_cast<int>(kRes - 1u));
        const int gz = std::clamp(static_cast<int>((wp.z - c.minAndVoxelSize.z) / c.minAndVoxelSize.w), 0, static_cast<int>(kRes - 1u));
        return halfToFloat(sdfHalf[static_cast<size_t>(gz) * kRes * kRes + static_cast<size_t>(gy) * kRes + static_cast<size_t>(gx)]);
    };

    EXPECT_LT(sampleNearest({-1.4f, 1.0f, 0.0f}), 0.0f); // inside left pillar
    EXPECT_LT(sampleNearest({ 0.0f, 2.5f, 0.0f}), 0.0f); // inside top lintel
    EXPECT_GT(sampleNearest({ 0.0f, 0.9f, 0.0f}), 0.1f); // open hollow doorway

    device->DestroyBuffer(rb);
    pass.Shutdown();
    device->DestroyBuffer(dfBuf);
    device->DestroyBuffer(casBuf);
    device->Shutdown();
}

TEST(WorldDistanceFieldTest, GpuLocalLightShadowCastsSoftPenumbraFromPointLight)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    constexpr uint32 kWidth = 8u;
    constexpr uint32 kHeight = 8u;
    constexpr uint64_t kWorldId = 41u;

    std::vector<float> depthPixels(kWidth * kHeight, 0.25f);
    depthPixels[3u * kWidth + 0u] = 0.0f;
    const TextureHandle depthTex = CreateAndUploadTexture2D(*device, kWidth, kHeight, TextureFormat::R32_FLOAT,
                                                            depthPixels.data(), depthPixels.size() * sizeof(float));
    ASSERT_TRUE(depthTex.IsValid());

    WorldDistanceFieldFeature feature;
    WorldDistanceFieldConfig cfg{};
    cfg.resolution = 32u;
    cfg.cascadeCount = 2u;
    cfg.baseVoxelSize = 0.25f;
    cfg.maxDistance = 12.0f;
    feature.SetWorldPrimitives(kWorldId, {MakeWdfSphere({-0.5f, 2.0f, 0.5f}, 1.0f)}, cfg);

    WdfSelectedLocalLights sel{};
    sel.Count = 1u;
    sel.Lights[0].posAndRange = Mathematics::Vector4(-0.5f, 5.0f, 0.5f, 12.0f);
    sel.Lights[0].dirAndSourceRadius = Mathematics::Vector4(0.0f, 0.0f, 0.0f, 0.35f);

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 64u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);
    frame.BeginFrame(0);
    const RG::RGTexture depthRG =
        frame.ImportExternalTexture("LocShad.Depth", depthTex, ResourceState::ShaderResource, TextureFormat::R32_FLOAT);
    const RG::RGTexture outRG = feature.DeclareLocalLightShadows(
        frame, *device, kWorldId, 0u, {0.0f, 2.0f, 0.0f}, MakePlanarOrthoInverseViewProj(4.0f),
        sel, 12.0f, depthRG);
    ASSERT_TRUE(outRG.IsValid());
    frame.RequireTransferUsage(outRG, TextureUsage::TransferSrc);
    frame.MarkOutput(outRG);
    frame.Execute();
    device->WaitForIdle();

    const auto results = ReadbackRgba16fTexture(*device, frame, outRG, kWidth, kHeight);
    EXPECT_NEAR(results[3u * kWidth + 0u].x, 1.0f, 1e-2f); // sky
    EXPECT_LT(results[3u * kWidth + 3u].x, 0.10f);         // umbra under sphere
    EXPECT_GT(results[3u * kWidth + 7u].x, 0.90f);         // lit open ground

    feature.Shutdown();
    device->DestroyTexture(depthTex);
    device->Shutdown();
}

TEST(WorldDistanceFieldPolicy, CpuSweepWorldDistanceFieldHitsPrimitivesAndBakedMeshSdf)
{
    std::vector<WdfPrimitiveGPU> prims{
        MakeWdfSphere({0.0f, 1.0f, 0.0f}, 1.0f),
    };
    Mathematics::Vector3 hitPos{};
    Mathematics::Vector3 hitNormal{};
    ASSERT_TRUE(SweepWorldDistanceField(prims, {}, {0.0f, 4.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.1f, hitPos, hitNormal));
    EXPECT_NEAR(hitPos.y, 2.0f, 0.05f);
    EXPECT_GT(hitNormal.y, 0.9f);
    EXPECT_FALSE(SweepWorldDistanceField(prims, {}, {5.0f, 4.0f, 0.0f}, {5.0f, 1.0f, 0.0f}, 0.1f, hitPos, hitNormal));

    // Also confirm MeshSdf hollow arch lets rays pass through the open doorway while hitting the lintel.
    auto appendBox = [](Mesh& m, const Mathematics::Vector3& mn, const Mathematics::Vector3& mx)
    {
        const uint32 base = static_cast<uint32>(m.Vertices.size());
        const Mathematics::Vector3 corners[8] = {
            {mn.x, mn.y, mn.z}, {mx.x, mn.y, mn.z}, {mx.x, mx.y, mn.z}, {mn.x, mx.y, mn.z},
            {mn.x, mn.y, mx.z}, {mx.x, mn.y, mx.z}, {mx.x, mx.y, mx.z}, {mn.x, mx.y, mx.z}};
        for (const auto& c : corners)
        {
            Vertex v{};
            v.Position[0] = c.x;
            v.Position[1] = c.y;
            v.Position[2] = c.z;
            m.Vertices.push_back(v);
        }
        const uint32 faces[36] = {
            0,2,1, 0,3,2,  4,5,6, 4,6,7,  0,1,5, 0,5,4,
            2,3,7, 2,7,6,  0,4,7, 0,7,3,  1,2,6, 1,6,5};
        for (uint32 idx : faces)
            m.Indices.push_back(base + idx);
    };
    Mesh arch{};
    appendBox(arch, {-2.0f, 0.0f, -0.6f}, {-0.8f, 3.0f, 0.6f});
    appendBox(arch, { 0.8f, 0.0f, -0.6f}, { 2.0f, 3.0f, 0.6f});
    appendBox(arch, {-2.0f, 2.0f, -0.6f}, { 2.0f, 3.0f, 0.6f});
    const MeshDistanceFieldGrid grid = MeshGeometryUtils::BakeMeshDistanceField(arch, 16u, 0.12f);
    const Mathematics::Vector3 center = (grid.MinBounds + grid.MaxBounds) * 0.5f;
    const Mathematics::Vector3 halfExt = (grid.MaxBounds - grid.MinBounds) * 0.5f;
    const std::vector<WdfPrimitiveGPU> archPrims{
        MakeWdfMeshSdf(center, halfExt, Mathematics::Quaternion::Identity(), 0u, grid.DimX, 1.0f, 0.0f)};

    EXPECT_FALSE(SweepWorldDistanceField(archPrims, grid.Distances, {0.0f, 0.9f, -2.0f}, {0.0f, 0.9f, 2.0f}, 0.05f, hitPos, hitNormal));
    EXPECT_TRUE(SweepWorldDistanceField(archPrims, grid.Distances, {0.0f, 2.5f, -2.0f}, {0.0f, 2.5f, 2.0f}, 0.05f, hitPos, hitNormal));
    EXPECT_LT(hitNormal.z, -0.5f);
}

TEST(WorldDistanceFieldTest, GpuClipmapSkipsRebuildWhenStaticAndRebuildsOnlyMovedCascade)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    constexpr uint64_t kWorldId = 41u;
    WorldDistanceFieldFeature feature;
    WorldDistanceFieldConfig cfg{};
    cfg.resolution = 16u;
    cfg.cascadeCount = 2u;
    cfg.baseVoxelSize = 0.5f;
    cfg.maxDistance = 12.0f;
    feature.SetWorldPrimitives(kWorldId, {MakeWdfSphere({0.0f, 2.0f, 0.0f}, 1.0f)}, cfg);

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 64u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);

    // Frame 0: initial cold build.
    frame.BeginFrame(0);
    const WdfViewClipmapRG c0 = feature.EnsureViewClipmap(frame, *device, kWorldId, 0u, {0.0f, 0.0f, 0.0f}, 24.0f);
    ASSERT_TRUE(c0.IsValid());
    frame.Execute();
    device->WaitForIdle();
    EXPECT_EQ(feature.GetClipmapBuildCount(), 1u);
    EXPECT_EQ(feature.GetClipmapCacheHitCount(), 0u);

    // Frame 1: identical focus & primitives -> cache hit, zero rebuild.
    frame.BeginFrame(1);
    const WdfViewClipmapRG c1 = feature.EnsureViewClipmap(frame, *device, kWorldId, 0u, {0.0f, 0.0f, 0.0f}, 24.0f);
    ASSERT_TRUE(c1.IsValid());
    frame.Execute();
    device->WaitForIdle();
    EXPECT_EQ(feature.GetClipmapBuildCount(), 1u);
    EXPECT_EQ(feature.GetClipmapCacheHitCount(), 1u);

    // Frame 2: shift focus by 0.6m (snaps cascade 0 at 0.5m voxel, leaves cascade 1 at 1.0m? Wait: 0.6 -> 0.5 vs 1.0; use 0.45m for cascade 0 only).
    frame.BeginFrame(2);
    const WdfViewClipmapRG c2 = feature.EnsureViewClipmap(frame, *device, kWorldId, 0u, {0.45f, 0.0f, 0.0f}, 24.0f);
    ASSERT_TRUE(c2.IsValid());
    frame.Execute();
    device->WaitForIdle();
    EXPECT_EQ(feature.GetClipmapBuildCount(), 2u);

    // Frame 3: primitive content change invalidates cache.
    feature.SetWorldPrimitives(kWorldId, {MakeWdfSphere({1.0f, 2.0f, 0.0f}, 1.5f)}, cfg);
    frame.BeginFrame(3);
    const WdfViewClipmapRG c3 = feature.EnsureViewClipmap(frame, *device, kWorldId, 0u, {0.45f, 0.0f, 0.0f}, 24.0f);
    ASSERT_TRUE(c3.IsValid());
    frame.Execute();
    device->WaitForIdle();
    EXPECT_EQ(feature.GetClipmapBuildCount(), 3u);

    feature.Shutdown();
    device->Shutdown();
}

TEST(WorldDistanceFieldTest, GpuHalfResBilateralUpsamplePreservesDepthDiscontinuity)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";
    if (!device->IsTextureFormatSupported(
            TextureFormat::R32_UINT,
            static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource)))
        GTEST_SKIP() << "R32_UINT storage image unsupported";

    constexpr uint32 kFullW = 80u;
    constexpr uint32 kFullH = 80u;
    constexpr uint32 kHalfW = 40u;
    constexpr uint32 kHalfH = 40u;

    // Left half foreground (depth = 0.8), right half background (depth = 0.2).
    std::vector<float> depthPixels(kFullW * kFullH, 0.2f);
    for (uint32 y = 0u; y < kFullH; ++y)
        for (uint32 x = 0u; x < kFullW / 2u; ++x)
            depthPixels[y * kFullW + x] = 0.8f;

    // Half-res shadow texture: left half fully lit (1.0), right half shadowed (0.0).
    std::vector<uint16_t> halfPixels(kHalfW * kHalfH * 4u, 0u);
    auto floatToHalf = [](float v) -> uint16_t { return v > 0.5f ? 0x3C00u : 0x0000u; };
    for (uint32 y = 0u; y < kHalfH; ++y)
    {
        for (uint32 x = 0u; x < kHalfW; ++x)
        {
            const uint16_t h = floatToHalf(x < kHalfW / 2u ? 1.0f : 0.0f);
            const size_t idx = (static_cast<size_t>(y) * kHalfW + x) * 4u;
            halfPixels[idx + 0u] = h;
            halfPixels[idx + 1u] = h;
            halfPixels[idx + 2u] = h;
            halfPixels[idx + 3u] = h;
        }
    }

    const TextureHandle depthTex = CreateAndUploadTexture2D(*device, kFullW, kFullH, TextureFormat::R32_FLOAT,
                                                            depthPixels.data(), depthPixels.size() * sizeof(float));
    const TextureHandle wdfHalfTex = CreateAndUploadTexture2D(*device, kHalfW, kHalfH, TextureFormat::R16G16B16A16_FLOAT,
                                                              halfPixels.data(), halfPixels.size() * sizeof(uint16_t));
    ASSERT_TRUE(depthTex.IsValid() && wdfHalfTex.IsValid());

    WorldDistanceFieldPass pass;
    ASSERT_TRUE(pass.Initialize(*device));

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 64u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);
    frame.BeginFrame(0);

    const RG::RGTexture depthRG =
        frame.ImportExternalTexture("Bilateral.Depth", depthTex, ResourceState::ShaderResource, TextureFormat::R32_FLOAT);
    const RG::RGTexture halfRG =
        frame.ImportExternalTexture("Bilateral.Half", wdfHalfTex, ResourceState::ShaderResource, TextureFormat::R16G16B16A16_FLOAT);
    TextureDesc maskDesc{};
    maskDesc.width = kFullW;
    maskDesc.height = kFullH;
    maskDesc.format = static_cast<uint32_t>(TextureFormat::R32_UINT);
    maskDesc.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource | TextureUsage::TransferSrc);
    const RG::RGTexture maskRG = frame.CreateTexture("Bilateral.Mask", maskDesc);
    ASSERT_TRUE(pass.DeclareCombineShadowMask(frame, depthRG, halfRG, {}, kFullW, kFullH, maskRG));
    frame.RequireTransferUsage(maskRG, TextureUsage::TransferSrc);
    frame.MarkOutput(maskRG);
    frame.Execute();
    device->WaitForIdle();

    const auto out = ReadbackR32UintTexture(*device, frame, maskRG, kFullW, kFullH);
    // Right beside the discontinuity: foreground pixel (39, 40) stays fully lit; background pixel (40, 40) stays shadowed.
    EXPECT_GT(out[40u * kFullW + 39u] & 255u, 240u);
    EXPECT_LT(out[40u * kFullW + 40u] & 255u, 15u);

    pass.Shutdown();
    device->DestroyTexture(wdfHalfTex);
    device->DestroyTexture(depthTex);
    device->Shutdown();
}

TEST(WorldDistanceFieldPolicy, CpuTraceRayAndSkyVisibilityDistinguishOpenSkyFromCeiling)
{
    constexpr uint64_t kWorldId = 59u;
    WorldDistanceFieldFeature feature;
    feature.SetWorldPrimitives(kWorldId, {MakeWdfBox({0.0f, 3.0f, 0.0f}, {4.0f, 0.5f, 4.0f})});

    float hitT = 0.0f;
    Mathematics::Vector3 hitN{};
    ASSERT_TRUE(feature.TraceRay(kWorldId, {0.0f, 0.5f, 0.0f}, {0.0f, 1.0f, 0.0f}, 10.0f, hitT, hitN));
    EXPECT_NEAR(hitT, 2.0f, 0.05f);
    EXPECT_LT(hitN.y, -0.9f);
    EXPECT_FALSE(feature.TraceRay(kWorldId, {12.0f, 0.5f, 0.0f}, {0.0f, 1.0f, 0.0f}, 10.0f, hitT, hitN));

    const float coveredVis = feature.EstimateSkyVisibility(kWorldId, {0.0f, 1.0f, 0.0f}, 10.0f);
    const float openVis = feature.EstimateSkyVisibility(kWorldId, {14.0f, 1.0f, 0.0f}, 10.0f);
    EXPECT_LT(coveredVis, 0.35f);
    EXPECT_GT(openVis, 0.90f);
}

TEST(WorldDistanceFieldTest, GpuDebugOverlayRendersAllWdfDebugModesWithoutCorruption)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    constexpr uint32 kW = 16u;
    constexpr uint32 kH = 16u;
    constexpr uint64_t kWorldId = 67u;

    std::vector<float> depthPixels(kW * kH, 0.25f);
    depthPixels[0] = 0.0f; // sky pixel
    const TextureHandle depthTex = CreateAndUploadTexture2D(*device, kW, kH, TextureFormat::R32_FLOAT,
                                                            depthPixels.data(), depthPixels.size() * sizeof(float));

    std::vector<uint16_t> scenePixels(kW * kH * 4u, 0x3800u); // 0.5 in half-float
    const TextureHandle sceneTex = CreateAndUploadTexture2D(*device, kW, kH, TextureFormat::R16G16B16A16_FLOAT,
                                                            scenePixels.data(), scenePixels.size() * sizeof(uint16_t));
    // Distinct GTAO texel: bent normal = (0, 1, 0), vis = 0.25.
    auto f2h = [](float v) -> uint16_t {
        if (v == 0.0f) return 0u;
        if (v == 1.0f) return 0x3C00u;
        if (v == 0.25f) return 0x3400u;
        return 0x3800u;
    };
    std::vector<uint16_t> gtaoPixels(kW * kH * 4u, 0u);
    for (size_t i = 0u; i < kW * kH; ++i)
    {
        gtaoPixels[i * 4u + 0u] = f2h(0.0f);
        gtaoPixels[i * 4u + 1u] = f2h(1.0f);
        gtaoPixels[i * 4u + 2u] = f2h(0.0f);
        gtaoPixels[i * 4u + 3u] = f2h(0.25f);
    }
    const TextureHandle gtaoTex = CreateAndUploadTexture2D(*device, kW, kH, TextureFormat::R16G16B16A16_FLOAT,
                                                           gtaoPixels.data(), gtaoPixels.size() * sizeof(uint16_t));
    ASSERT_TRUE(depthTex.IsValid() && sceneTex.IsValid() && gtaoTex.IsValid());

    WorldDistanceFieldFeature feature;
    WorldDistanceFieldConfig cfg{};
    cfg.resolution = 24u;
    cfg.cascadeCount = 1u;
    cfg.baseVoxelSize = 0.25f;
    cfg.maxDistance = 12.0f;
    feature.SetWorldPrimitives(kWorldId, {MakeWdfSphere({0.0f, 1.0f, 0.0f}, 1.0f)}, cfg);

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 64u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);

    auto runMode = [&](WdfDebugMode mode, uint64_t fIdx) -> std::vector<Mathematics::Vector4>
    {
        feature.SetDebugMode(mode);
        frame.BeginFrame(fIdx);
        const RG::RGTexture scRG =
            frame.ImportExternalTexture("Dbg.Scene", sceneTex, ResourceState::ShaderResource, TextureFormat::R16G16B16A16_FLOAT);
        const RG::RGTexture dRG =
            frame.ImportExternalTexture("Dbg.Depth", depthTex, ResourceState::ShaderResource, TextureFormat::R32_FLOAT);
        const RG::RGTexture gRG =
            frame.ImportExternalTexture("Dbg.Gtao", gtaoTex, ResourceState::ShaderResource, TextureFormat::R16G16B16A16_FLOAT);
        const RG::RGTexture outRG = feature.DeclareDebugOverlay(
            frame, *device, kWorldId, 0u, {0.0f, 1.0f, 0.0f}, MakePlanarOrthoInverseViewProj(4.0f),
            scRG, dRG, gRG, kW, kH);
        EXPECT_TRUE(outRG.IsValid());
        frame.RequireTransferUsage(outRG, TextureUsage::TransferSrc);
        frame.MarkOutput(outRG);
        frame.Execute();
        device->WaitForIdle();
        return ReadbackRgba16fTexture(*device, frame, outRG, kW, kH);
    };

    const auto mContours = runMode(WdfDebugMode::DistanceContours, 0);
    const auto mDfao = runMode(WdfDebugMode::DfaoVisibility, 1);
    const auto mBent = runMode(WdfDebugMode::BentNormals, 2);
    const auto mLocal = runMode(WdfDebugMode::LocalShadowMask, 3);

    for (const auto* buf : {&mContours, &mDfao, &mBent, &mLocal})
    {
        for (const auto& px : *buf)
            EXPECT_TRUE(std::isfinite(px.x) && std::isfinite(px.y) && std::isfinite(px.z) && std::isfinite(px.w));
    }
    EXPECT_NEAR(mDfao[8u * kW + 8u].x, 0.25f, 0.02f);
    EXPECT_NEAR(mBent[8u * kW + 8u].y, 1.0f, 0.02f);
    EXPECT_NEAR(mBent[8u * kW + 8u].x, 0.5f, 0.02f);
    // Contours mode preserves scene sky on pixel 0 and tints ground pixel differently from scene gray (0.5).
    EXPECT_NEAR(mContours[0].x, 0.5f, 0.02f);
    EXPECT_GT(std::abs(mContours[8u * kW + 8u].x - mContours[8u * kW + 8u].y) +
              std::abs(mContours[8u * kW + 8u].z - 0.5f), 0.05f);

    feature.Shutdown();
    device->DestroyTexture(gtaoTex);
    device->DestroyTexture(sceneTex);
    device->DestroyTexture(depthTex);
    device->Shutdown();
}

TEST(WorldDistanceFieldTest, GpuDebugOverlayFadesAtSdfMaxDistanceInsteadOfClippingWhite)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    constexpr uint32 kW = 16u;
    constexpr uint32 kH = 16u;
    constexpr uint64_t kWorldId = 83u;

    std::vector<float> depthPixels(kW * kH, 0.25f);
    const TextureHandle depthTex = CreateAndUploadTexture2D(*device, kW, kH, TextureFormat::R32_FLOAT,
                                                            depthPixels.data(), depthPixels.size() * sizeof(float));
    std::vector<uint16_t> scenePixels(kW * kH * 4u, 0x3800u); // 0.5 gray
    const TextureHandle sceneTex = CreateAndUploadTexture2D(*device, kW, kH, TextureFormat::R16G16B16A16_FLOAT,
                                                            scenePixels.data(), scenePixels.size() * sizeof(uint16_t));
    ASSERT_TRUE(depthTex.IsValid() && sceneTex.IsValid());

    WorldDistanceFieldFeature feature;
    WorldDistanceFieldConfig cfg{};
    cfg.resolution = 24u;
    cfg.cascadeCount = 1u;
    cfg.baseVoxelSize = 0.5f;
    cfg.maxDistance = 12.0f; // exact multiple of 0.5m contour period
    // Primitive far away so every sampled pixel clamps to d == 12.0 (sdfMaxDist).
    feature.SetWorldPrimitives(kWorldId, {MakeWdfSphere({40.0f, 1.0f, 0.0f}, 1.0f)}, cfg);
    feature.SetDebugMode(WdfDebugMode::DistanceContours);

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 64u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);
    frame.BeginFrame(0);
    const RG::RGTexture scRG =
        frame.ImportExternalTexture("ClipDbg.Scene", sceneTex, ResourceState::ShaderResource, TextureFormat::R16G16B16A16_FLOAT);
    const RG::RGTexture dRG =
        frame.ImportExternalTexture("ClipDbg.Depth", depthTex, ResourceState::ShaderResource, TextureFormat::R32_FLOAT);
    const RG::RGTexture outRG = feature.DeclareDebugOverlay(
        frame, *device, kWorldId, 0u, {0.0f, 1.0f, 0.0f}, MakePlanarOrthoInverseViewProj(4.0f),
        scRG, dRG, {}, kW, kH);
    ASSERT_TRUE(outRG.IsValid());
    frame.RequireTransferUsage(outRG, TextureUsage::TransferSrc);
    frame.MarkOutput(outRG);
    frame.Execute();
    device->WaitForIdle();

    const auto px = ReadbackRgba16fTexture(*device, frame, outRG, kW, kH);
    // Clamped far-field pixels must fade smoothly to the scene gray (0.5), never solid white contour line.
    EXPECT_NEAR(px[8u * kW + 8u].x, 0.5f, 0.02f);
    EXPECT_NEAR(px[8u * kW + 8u].y, 0.5f, 0.02f);
    EXPECT_NEAR(px[8u * kW + 8u].z, 0.5f, 0.02f);

    feature.Shutdown();
    device->DestroyTexture(sceneTex);
    device->DestroyTexture(depthTex);
    device->Shutdown();
}

TEST(WorldDistanceFieldTest, GpuAutoBaseVoxelCoversLargeTraceDistance)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    constexpr uint64_t kWorldId = 87u;
    WorldDistanceFieldFeature feature;
    WorldDistanceFieldConfig cfg{};
    cfg.resolution = 48u;
    cfg.cascadeCount = 4u;
    cfg.baseVoxelSize = 0.0f; // auto-fit
    cfg.maxDistance = 24.0f;
    feature.SetWorldPrimitives(kWorldId, {MakeWdfSphere({0.0f, 1.0f, 0.0f}, 1.0f)}, cfg);

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 64u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);
    frame.BeginFrame(0);
    const WdfViewClipmapRG clipmap = feature.EnsureViewClipmap(frame, *device, kWorldId, 0u, {0.0f, 0.0f, 0.0f}, 200.0f);
    ASSERT_TRUE(clipmap.IsValid());
    const float outerHalfExtent = 0.5f * static_cast<float>(clipmap.Resolution) *
                                  clipmap.BaseVoxelSize * static_cast<float>(1u << (clipmap.CascadeCount - 1u));
    EXPECT_GT(clipmap.BaseVoxelSize, 0.50f);
    EXPECT_GE(outerHalfExtent, 200.0f);

    frame.Execute();
    device->WaitForIdle();
    feature.Shutdown();
    device->Shutdown();
}

TEST(WorldDistanceFieldTest, Half2PackingHalvesSizeAndFarPrimitiveEditHitsCache)
{
    constexpr uint32 kRes = 32u;
    EXPECT_EQ(WdfDistanceBufferBytes(2u, kRes), 2u * kRes * kRes * kRes * sizeof(uint16_t));
    EXPECT_EQ(WdfDistanceBufferBytes(2u, kRes) * 2u, 2u * kRes * kRes * kRes * sizeof(float));

    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    constexpr uint64_t kWorldId = 91u;
    WorldDistanceFieldFeature feature;
    WorldDistanceFieldConfig cfg{};
    cfg.resolution = 31u; // odd input must be clamped to even (30) for half2 X-pair packing
    cfg.cascadeCount = 2u;
    cfg.baseVoxelSize = 0.25f;
    cfg.maxDistance = 8.0f;

    feature.SetWorldPrimitives(
        kWorldId,
        {MakeWdfSphere({0.0f, 0.0f, 0.0f}, 1.0f), MakeWdfSphere({200.0f, 0.0f, 0.0f}, 1.0f)},
        cfg);

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 64u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);

    frame.BeginFrame(0);
    const WdfViewClipmapRG c0 = feature.EnsureViewClipmap(frame, *device, kWorldId, 0u, {0.0f, 0.0f, 0.0f}, 8.0f);
    ASSERT_TRUE(c0.IsValid());
    EXPECT_EQ(c0.Resolution % 2u, 0u);
    frame.Execute();
    device->WaitForIdle();
    EXPECT_EQ(feature.GetClipmapBuildCount(), 1u);
    EXPECT_EQ(feature.GetClipmapCacheHitCount(), 0u);

    // Move the far primitive (200m -> 220m): outside every cascade + maxDistance, so clipmap cache must hit.
    feature.SetWorldPrimitives(
        kWorldId,
        {MakeWdfSphere({0.0f, 0.0f, 0.0f}, 1.0f), MakeWdfSphere({220.0f, 0.0f, 0.0f}, 1.0f)},
        cfg);
    frame.BeginFrame(1);
    const WdfViewClipmapRG c1 = feature.EnsureViewClipmap(frame, *device, kWorldId, 0u, {0.0f, 0.0f, 0.0f}, 8.0f);
    ASSERT_TRUE(c1.IsValid());
    frame.Execute();
    device->WaitForIdle();
    EXPECT_EQ(feature.GetClipmapBuildCount(), 1u);
    EXPECT_EQ(feature.GetClipmapCacheHitCount(), 1u);

    // Move the near primitive inside cascade 0: must rebuild.
    feature.SetWorldPrimitives(
        kWorldId,
        {MakeWdfSphere({1.0f, 0.0f, 0.0f}, 1.0f), MakeWdfSphere({220.0f, 0.0f, 0.0f}, 1.0f)},
        cfg);
    frame.BeginFrame(2);
    const WdfViewClipmapRG c2 = feature.EnsureViewClipmap(frame, *device, kWorldId, 0u, {0.0f, 0.0f, 0.0f}, 8.0f);
    ASSERT_TRUE(c2.IsValid());
    frame.Execute();
    device->WaitForIdle();
    EXPECT_EQ(feature.GetClipmapBuildCount(), 2u);
    EXPECT_EQ(feature.GetClipmapCacheHitCount(), 1u);

    feature.Shutdown();
    device->Shutdown();
}

TEST(WorldDistanceFieldTest, ChunkedTileCullingHandlesMoreThan512PrimitivesLosslessly)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    WorldDistanceFieldPass pass;
    ASSERT_TRUE(pass.Initialize(*device));

    constexpr uint32 kRes = 16u;
    constexpr float kMaxDist = 12.0f;
    const auto cascades = ComputeWdfCascades({0.0f, 0.0f, 0.0f}, 0.5f, kRes, 1u);

    // 600 primitives forces 2 cooperative tile-culling batches (kMaxTilePrims = 512).
    // Place the target sphere at index 575 (second batch) and keep the rest far away.
    std::vector<WdfPrimitiveGPU> primitives;
    primitives.reserve(600u);
    for (uint32 i = 0u; i < 600u; ++i)
    {
        const float x = 100.0f + static_cast<float>(i) * 2.0f;
        primitives.push_back(MakeWdfSphere({x, 0.0f, 0.0f}, 0.5f));
    }
    primitives[575] = MakeWdfSphere({0.25f, 0.25f, 0.25f}, 1.5f);

    const size_t casBytes = cascades.size() * sizeof(WdfCascadeGPU);
    const size_t dfBytes = WdfDistanceBufferBytes(cascades.size(), kRes);
    BufferDesc casDesc{casBytes, static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferDst),
                       BufferMemoryUsage::DeviceLocal};
    BufferDesc dfDesc{dfBytes, static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferSrc),
                      BufferMemoryUsage::Readback};
    dfDesc.flags = BufferCreateFlags::PersistentlyMapped;
    const BufferHandle casBuf = device->CreateBuffer(casDesc);
    const BufferHandle dfBuf = device->CreateBuffer(dfDesc);
    ASSERT_TRUE(casBuf.IsValid() && dfBuf.IsValid());

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 128u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);
    frame.BeginFrame(0);
    const RG::RGBuffer casRG = frame.ImportExternalBuffer("Chunk600.Cascades", casBuf, casDesc.size);
    const RG::RGBuffer dfRG = frame.ImportExternalBuffer("Chunk600.DF", dfBuf, dfDesc.size);
    ASSERT_TRUE(pass.DeclareUpdate(frame, cascades, primitives, kRes, kMaxDist, casRG, dfRG));
    frame.MarkOutput(dfRG);
    frame.Execute();
    device->WaitForIdle();

    std::vector<uint16_t> distsHalf(cascades.size() * kRes * kRes * kRes);
    void* p = device->MapBuffer(dfBuf);
    ASSERT_NE(p, nullptr);
    std::memcpy(distsHalf.data(), p, dfDesc.size);
    device->UnmapBuffer(dfBuf);

    const auto& cas = cascades[0];
    const float voxel = cas.minAndVoxelSize.w;
    for (uint32 gz = 4u; gz < 12u; gz += 2u)
    {
        for (uint32 gy = 4u; gy < 12u; gy += 2u)
        {
            for (uint32 gx = 4u; gx < 12u; ++gx)
            {
                const size_t idx = static_cast<size_t>(gz) * kRes * kRes + static_cast<size_t>(gy) * kRes + gx;
                const float gpuD = HalfToFloat(distsHalf[idx]);
                const Mathematics::Vector3 wp{
                    cas.minAndVoxelSize.x + (static_cast<float>(gx) + 0.5f) * voxel,
                    cas.minAndVoxelSize.y + (static_cast<float>(gy) + 0.5f) * voxel,
                    cas.minAndVoxelSize.z + (static_cast<float>(gz) + 0.5f) * voxel};
                const float cpuD = EvaluateWorldDistanceField(primitives, {}, wp, kMaxDist);
                EXPECT_NEAR(gpuD, cpuD, 0.02f) << "voxel (" << gx << "," << gy << "," << gz << ")";
            }
        }
    }

    pass.Shutdown();
    device->DestroyBuffer(dfBuf);
    device->DestroyBuffer(casBuf);
    device->Shutdown();
}
