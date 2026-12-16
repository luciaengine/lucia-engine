#include "Engine/Rendering/ClusterLOD/ClusterLODSoftwareRaster.h"
#include "Engine/Rendering/VirtualShadows/VirtualShadowSoftwareRaster.h"

#include "Mathematics/MatrixOps.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Core/ReverseZ.h"
#include "TestDeviceHelper.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <memory>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Rendering;
using namespace GameEngine::Engine::Renderer;

namespace
{

uint32 FloatToBits(const float f)
{
    uint32 u = 0u;
    std::memcpy(&u, &f, sizeof(u));
    return u;
}

float BitsToFloat(const uint32 u)
{
    float f = 0.0f;
    std::memcpy(&f, &u, sizeof(f));
    return f;
}

ClusterLODVertexGPU MakeVertex(const float x, const float y, const float z)
{
    ClusterLODVertexGPU v{};
    v.posU[0] = x;
    v.posU[1] = y;
    v.posU[2] = z;
    v.posU[3] = 0.0f;
    v.normalV[0] = 0.0f;
    v.normalV[1] = 0.0f;
    v.normalV[2] = -1.0f;
    v.normalV[3] = 0.0f;
    return v;
}

Mathematics::Matrix4x4 IdentityMat4()
{
    return Mathematics::Matrix4x4::Identity();
}

class VirtualShadowSoftwareRasterTest : public ::testing::Test
{
  protected:
    void TearDown() override
    {
        if (!m_Device)
            return;
        m_Device->WaitForIdle();
        m_Rasterizer.Shutdown();
        for (TextureHandle t : m_Textures)
            m_Device->DestroyTexture(t);
        for (BufferHandle b : m_Buffers)
            m_Device->DestroyBuffer(b);
    }

    BufferHandle MakeBuffer(const size_t bytes, const BufferUsage usage, const BufferMemoryUsage mem)
    {
        BufferDesc bd{};
        bd.size = std::max<size_t>(bytes, 16u);
        bd.usage = static_cast<uint32>(usage);
        bd.memoryUsage = mem;
        bd.debugName = "VirtualShadowSwRasterTest.Buffer";
        const BufferHandle b = m_Device->CreateBuffer(bd);
        EXPECT_TRUE(b.IsValid());
        if (b.IsValid())
            m_Buffers.push_back(b);
        return b;
    }

    template <typename T>
    BufferHandle MakeAndUpload(const std::vector<T>& items, const BufferUsage usage)
    {
        const size_t bytes = items.size() * sizeof(T);
        const BufferHandle b = MakeBuffer(bytes, usage, BufferMemoryUsage::Upload);
        if (b.IsValid() && bytes > 0u)
        {
            void* mapped = m_Device->MapBuffer(b);
            EXPECT_NE(mapped, nullptr);
            if (mapped)
            {
                std::memcpy(mapped, items.data(), bytes);
                m_Device->UnmapBuffer(b);
            }
        }
        return b;
    }

    std::unique_ptr<IDevice> m_Device;
    VirtualShadowSoftwareRasterizer m_Rasterizer;
    std::vector<BufferHandle> m_Buffers;
    std::vector<TextureHandle> m_Textures;
};

} // namespace

TEST(VirtualShadowSoftwareRasterPolicy, ClassifyPolicyFiltersSmallOpaqueStaticMeshlets)
{
    EXPECT_TRUE(ClassifyMeshletForVsmSoftwareRaster(8.0f, true, false, false));
    EXPECT_TRUE(ClassifyMeshletForVsmSoftwareRaster(kVsmSwDefaultMaxMeshletDiameterTexels, true, false, false));

    EXPECT_FALSE(ClassifyMeshletForVsmSoftwareRaster(kVsmSwDefaultMaxMeshletDiameterTexels + 0.1f, true, false, false));
    EXPECT_FALSE(ClassifyMeshletForVsmSoftwareRaster(8.0f, false, false, false));
    EXPECT_FALSE(ClassifyMeshletForVsmSoftwareRaster(8.0f, true, true, false));
    EXPECT_FALSE(ClassifyMeshletForVsmSoftwareRaster(8.0f, true, false, true));
    EXPECT_FALSE(ClassifyMeshletForVsmSoftwareRaster(0.0f, true, false, false));
    EXPECT_FALSE(ClassifyMeshletForVsmSoftwareRaster(-4.0f, true, false, false));
    EXPECT_FALSE(
        ClassifyMeshletForVsmSoftwareRaster(std::numeric_limits<float>::quiet_NaN(), true, false, false));
}

TEST(VirtualShadowSoftwareRasterPolicy, AbiStructsMatchStd430Layouts)
{
    EXPECT_EQ(sizeof(VsmSwPageViewGPU), 96u);
    EXPECT_EQ(offsetof(VsmSwPageViewGPU, tileAndFlags), 64u);
    EXPECT_EQ(offsetof(VsmSwPageViewGPU, depthBias), 80u);
    EXPECT_EQ(sizeof(VsmSwWorkItemGPU), 16u);
    EXPECT_EQ(sizeof(VsmSwDispatchStateGPU), 16u);
    EXPECT_EQ(sizeof(VsmSwRasterPushConstants), 16u);
    EXPECT_EQ(sizeof(VsmSwMergePushConstants), 16u);
}

TEST_F(VirtualShadowSoftwareRasterTest, GpuRasterizerWritesNearestReverseZDepthAndRespectsWindingAndClamp)
{
    m_Device = CreateVulkanDeviceFast();
    if (!m_Device)
        GTEST_SKIP() << "No graphics device available";
    ASSERT_TRUE(m_Rasterizer.Initialize(*m_Device));

    constexpr uint32 kPageTexels = kVirtualShadowPageTexels; // 128
    constexpr uint32 kPageArea = kPageTexels * kPageTexels;
    constexpr uint32 kPageSlots = 2u; // Slot 0: clamp off; Slot 1: depthClamp on + constant bias

    std::vector<VsmSwPageViewGPU> pageViews{
        MakeVsmSwPageView(IdentityMat4(), 0u, 0u, false, 0.0f, 0.0f, 64.0f),
        MakeVsmSwPageView(IdentityMat4(), 1u, 1u, true, -0.05f, 0.0f, 64.0f),
    };

    ClusterLODInstanceGPU instSingleSided{};
    ClusterLODInstanceGPU instTwoSided{};
    instTwoSided.boundsScaleFlags[1] = 1.0f;
    std::vector<ClusterLODInstanceGPU> instances{instSingleSided, instTwoSided};

    // Clip coords map via GE_ClusterNdcToPixel: px = (x*0.5+0.5)*128, py = (0.5 - y*0.5)*128.
    // CCW in Y-up clip space has negative signed area in Y-down pixel space -> front facing.
    std::vector<ClusterLODVertexGPU> vertices{
        // Cluster 0 (Slot 0, top-left quadrant, front-facing CCW, z=0.30): x in [-0.75, -0.25], y in [+0.25, +0.75]
        MakeVertex(-0.75f, 0.25f, 0.30f),
        MakeVertex(-0.25f, 0.25f, 0.30f),
        MakeVertex(-0.50f, 0.75f, 0.30f),

        // Cluster 1 (Slot 0, overlapping top-left center, front-facing CCW, z=0.80 -> nearer in Reverse-Z)
        MakeVertex(-0.65f, 0.30f, 0.80f),
        MakeVertex(-0.35f, 0.30f, 0.80f),
        MakeVertex(-0.50f, 0.65f, 0.80f),

        // Cluster 2 (Slot 0, bottom-right quadrant, CW backface -> culled for single-sided, drawn for two-sided)
        MakeVertex(0.25f, -0.75f, 0.65f),
        MakeVertex(0.50f, -0.25f, 0.65f),
        MakeVertex(0.75f, -0.75f, 0.65f),

        // Cluster 3 (Slot 0, bottom-left quadrant, span > 64 texels -> safely skipped by maxSpanTexels guard)
        MakeVertex(-0.90f, -0.90f, 0.70f),
        MakeVertex(0.25f, -0.90f, 0.70f),
        MakeVertex(-0.90f, -0.10f, 0.70f),

        // Cluster 4 (Slot 1, top-right quadrant, z=1.20 with depthClamp=true and constBias=-0.05 -> clamp to 1.0)
        MakeVertex(0.25f, 0.25f, 1.20f),
        MakeVertex(0.75f, 0.25f, 1.20f),
        MakeVertex(0.50f, 0.75f, 1.20f),

        // Cluster 5 (Slot 1, center biased, z=0.50 with constBias=-0.05 -> 0.45)
        MakeVertex(-0.20f, -0.20f, 0.50f),
        MakeVertex(0.20f, -0.20f, 0.50f),
        MakeVertex(0.00f, 0.20f, 0.50f),
    };

    std::vector<uint32> indices{
        0u, 1u, 2u,
        0u, 1u, 2u,
        0u, 1u, 2u,
        0u, 1u, 2u,
        0u, 1u, 2u,
        0u, 1u, 2u,
    };

    std::vector<ClusterLODClusterGPU> clusters(6u);
    for (uint32 c = 0u; c < 6u; ++c)
    {
        clusters[c].geomRange[0] = c * 3u;
        clusters[c].geomRange[1] = 3u;
        clusters[c].geomRange[2] = c * 3u;
        clusters[c].geomRange[3] = 1u;
    }

    std::vector<VsmSwWorkItemGPU> workItems{
        {0u, 0u, 0u, 0u},                        // far (0.30) top-left
        {0u, 1u, 0u, 0u},                        // near (0.80) overlap
        {0u, 2u, 0u, 0u},                        // single-sided backface -> culled
        {1u, 2u, 0u, kVsmSwWorkItemFlagTwoSided}, // two-sided backface at (0.50, -0.50)
        {0u, 3u, 0u, 0u},                        // oversized span (> 64 texels) -> skipped
        {0u, 4u, 1u, 0u},                        // clamped z=1.20 in slot 1
        {0u, 5u, 1u, 0u},                        // biased z=0.50 - 0.05 = 0.45 in slot 1
    };
    std::vector<VsmSwDispatchStateGPU> state{
        {static_cast<uint32>(workItems.size()), static_cast<uint32>(workItems.size()), kPageSlots, 0u},
    };

    const BufferHandle pageViewsBuf = MakeAndUpload(pageViews, BufferUsage::Storage);
    const BufferHandle instancesBuf = MakeAndUpload(instances, BufferUsage::Storage);
    const BufferHandle clustersBuf = MakeAndUpload(clusters, BufferUsage::Storage);
    const BufferHandle verticesBuf = MakeAndUpload(vertices, BufferUsage::Storage);
    const BufferHandle indicesBuf = MakeAndUpload(indices, BufferUsage::Storage);
    const BufferHandle workItemsBuf = MakeAndUpload(workItems, BufferUsage::Storage);
    const BufferHandle stateBuf = MakeAndUpload(state, BufferUsage::Storage);
    const size_t scratchBytes = static_cast<size_t>(kPageSlots) * kPageArea * sizeof(uint32);
    const BufferHandle scratchBuf =
        MakeBuffer(scratchBytes, BufferUsage::Storage | BufferUsage::TransferDst, BufferMemoryUsage::Readback);
    ASSERT_TRUE(pageViewsBuf.IsValid() && instancesBuf.IsValid() && clustersBuf.IsValid() && verticesBuf.IsValid() &&
                indicesBuf.IsValid() && workItemsBuf.IsValid() && stateBuf.IsValid() && scratchBuf.IsValid());

    auto cmd = m_Device->CreateCommandList(IDevice::QueueType::Graphics);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->FillBuffer(scratchBuf, 0u, scratchBytes, 0u);
    cmd->Barrier(ResourceBarrier::CreateBufferBarrier(scratchBuf, ResourceState::CopyDest,
                                                      ResourceState::UnorderedAccess));

    VsmSwRasterBindings bindings{};
    bindings.pageViews = {pageViewsBuf, 0u, pageViews.size() * sizeof(VsmSwPageViewGPU)};
    bindings.instances = {instancesBuf, 0u, instances.size() * sizeof(ClusterLODInstanceGPU)};
    bindings.clusters = {clustersBuf, 0u, clusters.size() * sizeof(ClusterLODClusterGPU)};
    bindings.vertices = {verticesBuf, 0u, vertices.size() * sizeof(ClusterLODVertexGPU)};
    bindings.indices = {indicesBuf, 0u, indices.size() * sizeof(uint32)};
    bindings.workItems = {workItemsBuf, 0u, workItems.size() * sizeof(VsmSwWorkItemGPU)};
    bindings.dispatchState = {stateBuf, 0u, sizeof(VsmSwDispatchStateGPU)};
    bindings.depthScratch = {scratchBuf, 0u, scratchBytes};

    // Pass 1 omits item 3 (two-sided) by setting a single-sided copy? Instead verify culled area separately:
    m_Rasterizer.RecordRasterize(*cmd, bindings, static_cast<uint32>(workItems.size()), kPageTexels);
    cmd->Barrier(ResourceBarrier::CreateBufferBarrier(scratchBuf, ResourceState::UnorderedAccess,
                                                      ResourceState::CopySource));
    cmd->End();
    m_Device->ExecuteCommandLists({cmd.get()});
    m_Device->WaitForIdle();

    std::vector<uint32> scratch(kPageSlots * kPageArea, 0u);
    void* mapped = m_Device->MapBuffer(scratchBuf);
    ASSERT_NE(mapped, nullptr);
    std::memcpy(scratch.data(), mapped, scratchBytes);
    m_Device->UnmapBuffer(scratchBuf);

    // Top-left overlap center: ndc=(-0.5, +0.45) -> px=32, py=35
    const float overlapCenter = BitsToFloat(scratch[35u * kPageTexels + 32u]);
    EXPECT_NEAR(overlapCenter, 0.80f, 1.0e-4f);

    // Top-left non-overlapping wing: ndc=(-0.66, +0.28) -> px=21, py=46
    const float farWing = BitsToFloat(scratch[46u * kPageTexels + 21u]);
    EXPECT_NEAR(farWing, 0.30f, 1.0e-4f);

    // Two-sided triangle center in bottom-right: ndc=(+0.5, -0.60) -> px=96, py=102
    const float twoSidedPx = BitsToFloat(scratch[102u * kPageTexels + 96u]);
    EXPECT_NEAR(twoSidedPx, 0.65f, 1.0e-4f);

    // Oversized span triangle in bottom-left must be skipped: ndc=(-0.50, -0.70) -> px=32, py=108
    const uint32 skippedWord = scratch[108u * kPageTexels + 32u];
    EXPECT_EQ(skippedWord, 0u);

    // Slot 1 clamped triangle: ndc=(+0.50, +0.45) -> px=96, py=35
    const float clampedDepth = BitsToFloat(scratch[kPageArea + 35u * kPageTexels + 96u]);
    EXPECT_NEAR(clampedDepth, 1.0f, 1.0e-4f);

    // Slot 1 biased triangle: ndc=(0.0, 0.0) -> px=64, py=64 -> 0.50 - 0.05 = 0.45
    const float biasedDepth = BitsToFloat(scratch[kPageArea + 64u * kPageTexels + 64u]);
    EXPECT_NEAR(biasedDepth, 0.45f, 1.0e-4f);

    // Also verify single-sided culling explicitly in isolation: single item {0, 2, 0, 0} leaves buffer zeroed.
    std::vector<VsmSwWorkItemGPU> singleCullItem{{0u, 2u, 0u, 0u}};
    std::vector<VsmSwDispatchStateGPU> singleCullState{{1u, 1u, kPageSlots, 0u}};
    const BufferHandle singleItemBuf = MakeAndUpload(singleCullItem, BufferUsage::Storage);
    const BufferHandle singleStateBuf = MakeAndUpload(singleCullState, BufferUsage::Storage);
    auto cmdCull = m_Device->CreateCommandList(IDevice::QueueType::Graphics);
    ASSERT_NE(cmdCull, nullptr);
    cmdCull->Begin();
    cmdCull->FillBuffer(scratchBuf, 0u, scratchBytes, 0u);
    cmdCull->Barrier(ResourceBarrier::CreateBufferBarrier(scratchBuf, ResourceState::CopyDest,
                                                          ResourceState::UnorderedAccess));
    bindings.workItems = {singleItemBuf, 0u, sizeof(VsmSwWorkItemGPU)};
    bindings.dispatchState = {singleStateBuf, 0u, sizeof(VsmSwDispatchStateGPU)};
    m_Rasterizer.RecordRasterize(*cmdCull, bindings, 1u, kPageTexels);
    cmdCull->Barrier(ResourceBarrier::CreateBufferBarrier(scratchBuf, ResourceState::UnorderedAccess,
                                                          ResourceState::CopySource));
    cmdCull->End();
    m_Device->ExecuteCommandLists({cmdCull.get()});
    m_Device->WaitForIdle();

    mapped = m_Device->MapBuffer(scratchBuf);
    ASSERT_NE(mapped, nullptr);
    std::memcpy(scratch.data(), mapped, scratchBytes);
    m_Device->UnmapBuffer(scratchBuf);
    EXPECT_EQ(scratch[102u * kPageTexels + 96u], 0u);
}

TEST_F(VirtualShadowSoftwareRasterTest, GpuMergeCompositesScratchIntoD32SfloatAtlasLayerRespectingReverseZ)
{
    m_Device = CreateVulkanDeviceFast();
    if (!m_Device)
        GTEST_SKIP() << "No graphics device available";
    ASSERT_TRUE(m_Rasterizer.Initialize(*m_Device));

    constexpr uint32 kPageTexels = kVirtualShadowPageTexels;
    constexpr uint32 kPageArea = kPageTexels * kPageTexels;

    TextureDesc atlasDesc{};
    atlasDesc.width = kPageTexels;
    atlasDesc.height = kPageTexels;
    atlasDesc.depth = 1u;
    atlasDesc.mipLevels = 1u;
    atlasDesc.arrayLayers = 1u;
    atlasDesc.sampleCount = 1u;
    atlasDesc.format = static_cast<uint32>(TextureFormat::D32_FLOAT);
    atlasDesc.usage = static_cast<uint32>(TextureUsage::DepthStencil | TextureUsage::ShaderResource |
                                          TextureUsage::TransferSrc);
    atlasDesc.flags = TextureCreateFlags::ForceArrayView;
    atlasDesc.debugName = "VirtualShadowSwMergeTest.Atlas";
    const TextureHandle atlas = m_Device->CreateTexture(atlasDesc);
    ASSERT_TRUE(atlas.IsValid());
    m_Textures.push_back(atlas);

    // Populate scratch with:
    //   left quarter (x < 32): 0.8f (nearer than clear 0.5f -> overwrites)
    //   second quarter (32 <= x < 64): 0.2f (farther than clear 0.5f -> rejected by Reverse-Z depth test)
    //   right half (x >= 64): 0u (untouched -> discarded, preserving 0.5f)
    std::vector<uint32> scratchData(kPageArea, 0u);
    for (uint32 y = 0u; y < kPageTexels; ++y)
    {
        for (uint32 x = 0u; x < 32u; ++x)
            scratchData[y * kPageTexels + x] = FloatToBits(0.8f);
        for (uint32 x = 32u; x < 64u; ++x)
            scratchData[y * kPageTexels + x] = FloatToBits(0.2f);
    }
    const size_t scratchBytes = scratchData.size() * sizeof(uint32);
    const BufferHandle scratchBuf = MakeAndUpload(scratchData, BufferUsage::Storage);
    const BufferHandle readbackBuf = MakeBuffer(scratchBytes, BufferUsage::TransferDst, BufferMemoryUsage::Readback);
    ASSERT_TRUE(scratchBuf.IsValid() && readbackBuf.IsValid());

    auto cmd = m_Device->CreateCommandList(IDevice::QueueType::Graphics);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->Barrier(ResourceBarrier::CreateTextureBarrier(atlas, ResourceState::Undefined, ResourceState::DepthWrite,
                                                       0u, 1u, 0u, 1u));

    // Step 1: Simulate HW raster pass writing 0.50f across the entire layer.
    RenderPassDesc clearPass{};
    clearPass.depthTarget = atlas;
    clearPass.clearDepth = true;
    clearPass.depthLoadOp = RenderPassDesc::LoadOp::Clear;
    clearPass.depthStoreOp = RenderPassDesc::StoreOp::Store;
    clearPass.clearDepthValue = 0.5f;
    clearPass.useDepthView = true;
    clearPass.depthViewDesc.aspect = TextureAspect::Depth;
    clearPass.depthViewDesc.baseLayer = 0u;
    clearPass.depthViewDesc.layerCount = 1u;
    clearPass.depthViewDesc.levelCount = 1u;
    cmd->BeginRenderPass(clearPass);
    cmd->EndRenderPass();

    // Step 2: Merge SW scratch depth with LoadOp::Load + GreaterOrEqual.
    RenderPassDesc mergePass{};
    mergePass.depthTarget = atlas;
    mergePass.clearDepth = false;
    mergePass.depthLoadOp = RenderPassDesc::LoadOp::Load;
    mergePass.depthStoreOp = RenderPassDesc::StoreOp::Store;
    mergePass.useDepthView = true;
    mergePass.depthViewDesc.aspect = TextureAspect::Depth;
    mergePass.depthViewDesc.baseLayer = 0u;
    mergePass.depthViewDesc.layerCount = 1u;
    mergePass.depthViewDesc.levelCount = 1u;
    cmd->BeginRenderPass(mergePass);
    m_Rasterizer.RecordMerge(*cmd, {{scratchBuf, 0u, scratchBytes}}, 0u, kPageTexels);
    cmd->EndRenderPass();

    cmd->Barrier(ResourceBarrier::CreateTextureBarrier(atlas, ResourceState::DepthWrite, ResourceState::CopySource,
                                                       0u, 1u, 0u, 1u));
    cmd->CopyTextureSubresourceToBuffer(atlas, 0u, 0u, readbackBuf, kPageTexels, kPageTexels);
    cmd->End();
    m_Device->ExecuteCommandLists({cmd.get()});
    m_Device->WaitForIdle();

    std::vector<float> actual(kPageArea, 0.0f);
    void* mapped = m_Device->MapBuffer(readbackBuf);
    ASSERT_NE(mapped, nullptr);
    std::memcpy(actual.data(), mapped, scratchBytes);
    m_Device->UnmapBuffer(readbackBuf);

    EXPECT_NEAR(actual[64u * kPageTexels + 16u], 0.8f, 1.0e-4f);  // nearer SW depth won
    EXPECT_NEAR(actual[64u * kPageTexels + 48u], 0.5f, 1.0e-4f);  // farther SW depth rejected
    EXPECT_NEAR(actual[64u * kPageTexels + 96u], 0.5f, 1.0e-4f);  // zeroed SW texel discarded
}
