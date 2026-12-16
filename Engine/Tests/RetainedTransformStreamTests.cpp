#include <gtest/gtest.h>

#include "Mathematics/MatrixOps.h"
#include "Rendering/Common/MatrixUtils.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/GPUScene.h"
#include "Rendering/Core/PassPhase.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RetainedTransformStream.h"
#include "TestDeviceHelper.h"

#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Rendering;

namespace
{

constexpr uint32 kInstanceFlagMirrored = 1u << 4u;

GPUInstance MakeSeedInstance(const uint32 index)
{
    GPUInstance inst{};
    inst.transform = Mathematics::Matrix4x4::Translation({static_cast<float>(index) * 3.0f, 1.0f, -2.0f});
    inst.prevTransform = Mathematics::Matrix4x4::Identity();
    inst.normalMatrixCol0 = {1.0f, 0.0f, 0.0f};
    inst.renderLayerMask = 0x100u + index;
    inst.normalMatrixCol1 = {0.0f, 1.0f, 0.0f, 1.25f + 0.1f * static_cast<float>(index)};
    inst.normalMatrixCol2 = {0.0f, 0.0f, 1.0f, 0.5f + 0.05f * static_cast<float>(index)};
    inst.meshIndex = 100u + index;
    inst.materialIndex = 200u + index;
    inst.flags = (index == 5u) ? 0x3u : (0x3u | kInstanceFlagMirrored);
    inst.lodBias = 0.25f * static_cast<float>(index);
    inst.boundingCenter = {static_cast<float>(index), 0.0f, 0.0f};
    inst.boundingRadius = 1.5f;
    inst.skinPaletteOffset = 7u + index;
    inst.runtimeId = 42u + index;
    inst.sectorPacked[0] = index;
    inst.sectorPacked[1] = index * 2u;
    inst.custom0 = {0.1f, 0.2f, 0.3f, static_cast<float>(index)};
    return inst;
}

} // namespace

TEST(RetainedTransformStreamPolicy, PackRecordEncodesAffineRowsAndSpanCorrectly)
{
    EXPECT_EQ(sizeof(RetainedTransformRecordGPU), 80u);

    const Mathematics::Matrix4x4 m = Mathematics::Matrix4x4::Translation({10.0f, -20.0f, 30.0f}) *
                                     Mathematics::MakeScale({2.0f, 3.0f, 4.0f});
    uint32 sp0 = 0u;
    uint32 sp1 = 0u;
    PackSector(2, -1, 4, sp0, sp1);
    const RetainedTransformRecordGPU rec =
        PackRetainedTransformRecord(17u, 3u, m, {1.0f, 2.0f, 3.0f}, 9.5f, sp0, sp1, kRetainedTransformDefaultFlags);

    EXPECT_FLOAT_EQ(rec.row0[0], 2.0f);
    EXPECT_FLOAT_EQ(rec.row0[3], 10.0f);
    EXPECT_FLOAT_EQ(rec.row1[1], 3.0f);
    EXPECT_FLOAT_EQ(rec.row1[3], -20.0f);
    EXPECT_FLOAT_EQ(rec.row2[2], 4.0f);
    EXPECT_FLOAT_EQ(rec.row2[3], 30.0f);
    EXPECT_FLOAT_EQ(rec.boundingSphere[0], 1.0f);
    EXPECT_FLOAT_EQ(rec.boundingSphere[3], 9.5f);
    EXPECT_EQ(rec.sectorPacked0, sp0);
    EXPECT_EQ(rec.sectorPacked1, sp1);
    EXPECT_EQ(rec.slotAndSpan & 0x00FFFFFFu, 17u);
    EXPECT_EQ((rec.slotAndSpan >> 24u) + 1u, 3u);
}

TEST(RetainedTransformStreamTest, GpuScatterUpdatesMultiSubmeshSpanPrevTransformNormalMatrixAndMirrorFlagPreservingMetadata)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    RetainedTransformStream stream;
    ASSERT_TRUE(stream.Initialize(*device));

    constexpr uint32 kInstanceCount = 6u;
    std::vector<GPUInstance> seed(kInstanceCount);
    for (uint32 i = 0u; i < kInstanceCount; ++i)
        seed[i] = MakeSeedInstance(i);

    const Mathematics::Matrix4x4 spanXform = Mathematics::Matrix4x4::Translation({4.0f, -6.0f, 12.0f}) *
                                             Mathematics::MakeScale({2.0f, 0.5f, 4.0f});
    const Mathematics::Matrix4x4 mirroredXform = Mathematics::Matrix4x4::Translation({-2.0f, 5.0f, 1.0f}) *
                                                 Mathematics::MakeScale({-1.0f, 1.0f, 1.0f});

    uint32 sp0 = 0u;
    uint32 sp1 = 0u;
    PackSector(3, -2, 5, sp0, sp1);
    const std::vector<RetainedTransformRecordGPU> records{
        PackRetainedTransformRecord(1u, 3u, spanXform, {1.5f, 2.5f, -3.5f}, 12.25f, sp0, sp1),
        PackRetainedTransformRecord(5u, 1u, mirroredXform, {-1.0f, 0.0f, 2.0f}, 4.0f, 0u, 0u),
    };

    BufferDesc instDesc{};
    instDesc.size = kInstanceCount * sizeof(GPUInstance);
    instDesc.usage = static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferDst | BufferUsage::TransferSrc);
    instDesc.memoryUsage = BufferMemoryUsage::Readback;
    const BufferHandle instBuf = device->CreateBuffer(instDesc);

    BufferDesc recDesc{};
    recDesc.size = records.size() * sizeof(RetainedTransformRecordGPU);
    recDesc.usage = static_cast<uint32>(BufferUsage::Storage);
    recDesc.memoryUsage = BufferMemoryUsage::Upload;
    const BufferHandle recBuf = device->CreateBuffer(recDesc);
    ASSERT_TRUE(instBuf.IsValid() && recBuf.IsValid());

    {
        void* pInst = device->MapBuffer(instBuf);
        ASSERT_NE(pInst, nullptr);
        std::memcpy(pInst, seed.data(), instDesc.size);
        device->UnmapBuffer(instBuf);

        void* pRec = device->MapBuffer(recBuf);
        ASSERT_NE(pRec, nullptr);
        std::memcpy(pRec, records.data(), recDesc.size);
        device->UnmapBuffer(recBuf);
    }

    auto cmd = device->CreateCommandList(IDevice::QueueType::Graphics);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    stream.RecordScatter(*cmd, recBuf, 0u, instBuf, static_cast<uint32>(records.size()), kInstanceCount);
    cmd->Barrier(ResourceBarrier::CreateBufferBarrier(instBuf, ResourceState::UnorderedAccess,
                                                      ResourceState::CopySource));
    cmd->End();
    device->ExecuteCommandLists({cmd.get()});
    device->WaitForIdle();

    std::vector<GPUInstance> actual(kInstanceCount);
    {
        void* pOut = device->MapBuffer(instBuf);
        ASSERT_NE(pOut, nullptr);
        std::memcpy(actual.data(), pOut, instDesc.size);
        device->UnmapBuffer(instBuf);
    }

    // Untouched rows 0 and 4 must stay byte-identical.
    EXPECT_EQ(std::memcmp(&actual[0], &seed[0], sizeof(GPUInstance)), 0);
    EXPECT_EQ(std::memcmp(&actual[4], &seed[4], sizeof(GPUInstance)), 0);

    // Span rows 1..3 receive transform, shifted prevTransform, inverse-transpose normal matrix, bounds, and metadata intact.
    for (uint32 slot = 1u; slot <= 3u; ++slot)
    {
        for (int k = 0; k < 16; ++k)
        {
            EXPECT_FLOAT_EQ(actual[slot].prevTransform.Data()[k], seed[slot].transform.Data()[k]);
            EXPECT_FLOAT_EQ(actual[slot].transform.Data()[k], spanXform.Data()[k]);
        }
        EXPECT_NEAR(actual[slot].normalMatrixCol0.x, 0.5f, 1.0e-5f);
        EXPECT_NEAR(actual[slot].normalMatrixCol1.y, 2.0f, 1.0e-5f);
        EXPECT_NEAR(actual[slot].normalMatrixCol2.z, 0.25f, 1.0e-5f);
        EXPECT_FLOAT_EQ(actual[slot].boundingCenter.x, 1.5f);
        EXPECT_FLOAT_EQ(actual[slot].boundingRadius, 12.25f);
        EXPECT_EQ(actual[slot].sectorPacked[0], sp0);
        EXPECT_EQ(actual[slot].sectorPacked[1], sp1);
        EXPECT_EQ(actual[slot].flags & kInstanceFlagMirrored, 0u);

        // Metadata fields untouched:
        EXPECT_EQ(actual[slot].renderLayerMask, seed[slot].renderLayerMask);
        EXPECT_FLOAT_EQ(actual[slot].normalMatrixCol1.w, seed[slot].normalMatrixCol1.w);
        EXPECT_FLOAT_EQ(actual[slot].normalMatrixCol2.w, seed[slot].normalMatrixCol2.w);
        EXPECT_EQ(actual[slot].meshIndex, seed[slot].meshIndex);
        EXPECT_EQ(actual[slot].materialIndex, seed[slot].materialIndex);
        EXPECT_EQ(actual[slot].skinPaletteOffset, seed[slot].skinPaletteOffset);
        EXPECT_EQ(actual[slot].runtimeId, seed[slot].runtimeId);
        EXPECT_FLOAT_EQ(actual[slot].custom0.w, seed[slot].custom0.w);
    }

    // Slot 5 negative-determinant transform sets mirrored winding bit.
    EXPECT_NE(actual[5].flags & kInstanceFlagMirrored, 0u);
    for (int k = 0; k < 16; ++k)
    {
        EXPECT_FLOAT_EQ(actual[5].transform.Data()[k], mirroredXform.Data()[k]);
        EXPECT_FLOAT_EQ(actual[5].prevTransform.Data()[k], seed[5].transform.Data()[k]);
    }

    stream.Shutdown();
    device->DestroyBuffer(recBuf);
    device->DestroyBuffer(instBuf);
    device->Shutdown();
}

TEST(RetainedTransformStreamTest, RenderGraphDeclareScatterPassUpdatesRetainedInstances)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    RetainedTransformStream stream;
    ASSERT_TRUE(stream.Initialize(*device));

    constexpr uint32 kInstanceCount = 2u;
    std::vector<GPUInstance> seed{MakeSeedInstance(0u), MakeSeedInstance(1u)};
    BufferDesc instDesc{};
    instDesc.size = kInstanceCount * sizeof(GPUInstance);
    instDesc.usage = static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferDst | BufferUsage::TransferSrc);
    instDesc.memoryUsage = BufferMemoryUsage::Readback;
    const BufferHandle instBuf = device->CreateBuffer(instDesc);
    ASSERT_TRUE(instBuf.IsValid());
    {
        void* p = device->MapBuffer(instBuf);
        ASSERT_NE(p, nullptr);
        std::memcpy(p, seed.data(), instDesc.size);
        device->UnmapBuffer(instBuf);
    }

    const Mathematics::Matrix4x4 moved = Mathematics::Matrix4x4::Translation({7.0f, 8.0f, 9.0f});
    const std::vector<RetainedTransformRecordGPU> records{
        PackRetainedTransformRecord(1u, 1u, moved, {0.0f, 0.0f, 0.0f}, 3.0f),
    };

    RenderGraph::RGResourcePool persistent(device.get());
    RenderGraph::RGTransientPool transient(device.get());
    RenderGraph::RGUploadRing ring(device.get(), 2u, 4096u);
    RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);
    frame.BeginFrame(0);
    const RenderGraph::RGBuffer instRG = frame.ImportExternalBuffer("RetainedTest.Instances", instBuf, instDesc.size);
    ASSERT_TRUE(
        stream.DeclareScatterPass(frame, instRG, records, kInstanceCount, "RetainedTest.Scatter", PassPhase::kDefault));
    frame.MarkOutput(instRG);
    frame.Execute();
    device->WaitForIdle();

    std::vector<GPUInstance> actual(kInstanceCount);
    {
        void* p = device->MapBuffer(instBuf);
        ASSERT_NE(p, nullptr);
        std::memcpy(actual.data(), p, instDesc.size);
        device->UnmapBuffer(instBuf);
    }
    EXPECT_EQ(std::memcmp(&actual[0], &seed[0], sizeof(GPUInstance)), 0);
    EXPECT_EQ(std::memcmp(&actual[1].transform, &moved, sizeof(Mathematics::Matrix4x4)), 0);
    EXPECT_EQ(std::memcmp(&actual[1].prevTransform, &seed[1].transform, sizeof(Mathematics::Matrix4x4)), 0);

    stream.Shutdown();
    device->DestroyBuffer(instBuf);
    device->Shutdown();
}

TEST(RetainedTransformStreamTest, GPUSceneUpdateInstanceTransformScattersViaCompactStreamWithoutFullUpload)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    GPUScene scene(device.get());
    ASSERT_TRUE(scene.Initialize(64u, 16u, true));
    if (!scene.IsRetainedTransformStreamReady())
        GTEST_SKIP() << "retained_transform_scatter.shaderpkg unavailable in this test environment";

    constexpr uint32 kCount = 4u;
    std::vector<GPUInstance> seeds;
    for (uint32 i = 0u; i < kCount; ++i)
    {
        const GPUInstance s = MakeSeedInstance(i);
        seeds.push_back(s);
        ASSERT_EQ(scene.AddInstance(s), i);
    }

    // Flush initial upload for every frame-in-flight slot cleanly.
    const uint32 ringDepth = std::max(device->GetFramesInFlight(), 1u);
    for (uint32 s = 0u; s < ringDepth; ++s)
    {
        scene.BeginFrame();
        scene.EndFrame();
    }

    const uint64 uploadBytesBefore = scene.GetInstanceUploadBytesTotal();
    const uint64 scatterRecordsBefore = scene.GetTransformScatterRecordCountTotal();

    const Mathematics::Matrix4x4 moved =
        Mathematics::Matrix4x4::Translation({12.0f, -4.0f, 8.0f}) * Mathematics::MakeScale({2.0f, 1.0f, 0.5f});
    uint32 sp0 = 0u;
    uint32 sp1 = 0u;
    PackSector(5, -3, 7, sp0, sp1);
    const Mathematics::Vector3 newCenter(2.5f, 3.5f, -1.5f);

    ASSERT_TRUE(scene.UpdateInstanceTransform(1u, moved, newCenter, 6.25f, sp0, sp1));
    EXPECT_EQ(scene.GetPendingTransformScatterCount(), 1u);

    if (scene.IsDirty())
        scene.FlushGPUBuffers();

    const uint64 uploadBytesAfterFlush = scene.GetInstanceUploadBytesTotal();
    // 240-byte full row CPU upload must NOT occur for InstanceDataBuffer (only optional 44-byte ScatterHot if enabled).
    EXPECT_LE(uploadBytesAfterFlush - uploadBytesBefore, 44u);

    RenderGraph::RGResourcePool persistent(device.get());
    RenderGraph::RGTransientPool transient(device.get());
    RenderGraph::RGUploadRing ring(device.get(), 2u, 4096u);
    RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);
    frame.BeginFrame(0);
    const GPUScene::GPUSceneFrameRG sceneRG = scene.ImportFrameResources(frame);
    ASSERT_TRUE(scene.DeclarePendingTransformScatter(frame, sceneRG, PassPhase::kEarlySetup));
    EXPECT_EQ(scene.GetPendingTransformScatterCount(), 0u);
    frame.MarkOutput(sceneRG.Instances);
    frame.Execute();
    device->WaitForIdle();

    EXPECT_EQ(scene.GetTransformScatterRecordCountTotal(), scatterRecordsBefore + 1u);
    EXPECT_EQ(scene.GetTransformScatterBytesTotal(), sizeof(RetainedTransformRecordGPU));

    BufferDesc readDesc{};
    readDesc.size = kCount * sizeof(GPUInstance);
    readDesc.usage = static_cast<uint32>(BufferUsage::TransferDst);
    readDesc.memoryUsage = BufferMemoryUsage::Readback;
    const BufferHandle readBuf = device->CreateBuffer(readDesc);
    ASSERT_TRUE(readBuf.IsValid());

    auto cmd = device->CreateCommandList(IDevice::QueueType::Graphics);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->CopyBuffer(scene.GetInstanceBuffer(), readBuf, readDesc.size);
    cmd->End();
    device->ExecuteCommandLists({cmd.get()});
    device->WaitForIdle();

    std::vector<GPUInstance> actual(kCount);
    void* mapped = device->MapBuffer(readBuf);
    ASSERT_NE(mapped, nullptr);
    std::memcpy(actual.data(), mapped, readDesc.size);
    device->UnmapBuffer(readBuf);

    // Slot 0 and Slot 2 stayed untouched.
    EXPECT_EQ(std::memcmp(&actual[0], &seeds[0], sizeof(GPUInstance)), 0);
    EXPECT_EQ(std::memcmp(&actual[2], &seeds[2], sizeof(GPUInstance)), 0);

    // Slot 1 received compact GPU scatter update while preserving non-transform metadata.
    EXPECT_EQ(std::memcmp(&actual[1].transform, &moved, sizeof(Mathematics::Matrix4x4)), 0);
    EXPECT_EQ(std::memcmp(&actual[1].prevTransform, &seeds[1].transform, sizeof(Mathematics::Matrix4x4)), 0);
    EXPECT_FLOAT_EQ(actual[1].boundingCenter.x, newCenter.x);
    EXPECT_FLOAT_EQ(actual[1].boundingCenter.y, newCenter.y);
    EXPECT_FLOAT_EQ(actual[1].boundingCenter.z, newCenter.z);
    EXPECT_FLOAT_EQ(actual[1].boundingRadius, 6.25f);
    EXPECT_EQ(actual[1].sectorPacked[0], sp0);
    EXPECT_EQ(actual[1].sectorPacked[1], sp1);
    EXPECT_EQ(actual[1].meshIndex, seeds[1].meshIndex);
    EXPECT_EQ(actual[1].materialIndex, seeds[1].materialIndex);
    EXPECT_EQ(actual[1].renderLayerMask, seeds[1].renderLayerMask);

    device->DestroyBuffer(readBuf);
    scene.Shutdown();
    device->Shutdown();
}

TEST(RetainedTransformStreamTest, GPUSceneUpdateInstanceTransformMatchesMatrixUtilsAndSettlesPrevTransform)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    GPUScene scene(device.get());
    ASSERT_TRUE(scene.Initialize(16u, 8u, true));

    GPUInstance seed = MakeSeedInstance(2u);
    seed.flags &= ~kInstanceFlagMirrored;
    const uint32 slot = scene.AddInstance(seed);
    ASSERT_EQ(slot, 0u);

    const Mathematics::Matrix4x4 rotatedScaled =
        Mathematics::Matrix4x4::Translation({3.0f, -2.0f, 5.0f}) *
        Mathematics::MakeRotationY(0.75f) *
        Mathematics::MakeScale({-1.5f, 2.0f, 0.5f});

    Mathematics::Vector4 expectedN0{};
    Mathematics::Vector4 expectedN1{};
    Mathematics::Vector4 expectedN2{};
    bool expectedMirrored = false;
    Rendering::MatrixUtils::ComputeNormalMatrixColumns(
        rotatedScaled.Data(), expectedN0, expectedN1, expectedN2, &expectedMirrored);
    ASSERT_TRUE(expectedMirrored);

    const Mathematics::Vector3 center(1.0f, 2.0f, 3.0f);
    scene.UpdateInstanceTransform(slot, rotatedScaled, center, 4.0f, 11u, 22u);

    const GPUInstance& moved = scene.GetInstances()[slot];
    const Vector3 expectedCol0(expectedN0.x, expectedN0.y, expectedN0.z);
    expectedN1.w = seed.normalMatrixCol1.w;
    expectedN2.w = seed.normalMatrixCol2.w;
    EXPECT_EQ(std::memcmp(&moved.normalMatrixCol0, &expectedCol0, sizeof(Vector3)), 0);
    EXPECT_EQ(std::memcmp(&moved.normalMatrixCol1, &expectedN1, sizeof(Vector4)), 0);
    EXPECT_EQ(std::memcmp(&moved.normalMatrixCol2, &expectedN2, sizeof(Vector4)), 0);
    EXPECT_NE(moved.flags & kInstanceFlagMirrored, 0u);
    EXPECT_EQ(std::memcmp(&moved.prevTransform, &seed.transform, sizeof(Mathematics::Matrix4x4)), 0);
    EXPECT_EQ(std::memcmp(&moved.transform, &rotatedScaled, sizeof(Mathematics::Matrix4x4)), 0);

    // Same transform after a move must still settle prevTransform to current transform.
    scene.UpdateInstanceTransform(slot, rotatedScaled, center, 4.0f, 11u, 22u);
    const GPUInstance& settled = scene.GetInstances()[slot];
    EXPECT_EQ(std::memcmp(&settled.prevTransform, &rotatedScaled, sizeof(Mathematics::Matrix4x4)), 0);
    EXPECT_EQ(std::memcmp(&settled.transform, &rotatedScaled, sizeof(Mathematics::Matrix4x4)), 0);

    // Repeating once already settled is a no-op.
    EXPECT_FALSE(scene.UpdateInstanceTransform(slot, rotatedScaled, center, 4.0f, 11u, 22u));

    scene.Shutdown();
    device->Shutdown();
}
