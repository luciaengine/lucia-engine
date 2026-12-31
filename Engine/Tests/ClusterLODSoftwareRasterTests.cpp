// GPU tests for ClusterLODSoftwareRasterizer: dual-ended SW/HW culling + page request priority,
// 2-pass Reverse-Z atomicMax SW compute rasterization, and octahedral normal + UV attribute resolve.
#include <gtest/gtest.h>

#include "Assets/ClusterLOD/MeshClusterLODAsset.h"
#include "Assets/MeshLODGenerator.h"
#include "ClusterLODTestMesh.h"
#include "Engine/Rendering/ClusterLOD/ClusterLODGpuBuilder.h"
#include "Engine/Rendering/ClusterLOD/ClusterLODSoftwareRaster.h"
#include "Engine/Rendering/ClusterLOD/ClusterLODVisMaterialShadeFeature.h"
#include "Engine/Rendering/ClusterLOD/ClusterLODVisPipelineFeature.h"
#include "Engine/Rendering/Pipeline/Nodes/EngineNodeTypes.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "FileSystem/SharedFileRead.h"
#include "HeldPipelineBuilds.h"
#include "TestTempDir.h"
#include "Mathematics/HalfFloat.h"
#include "Mathematics/MatrixOps.h"
#include "Mathematics/Octahedral.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/DeviceFormatting.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGResourcePool.h"
#include "Rendering/Core/RenderGraph/RGTransientPool.h"
#include "Rendering/Core/RenderGraph/RGUploadRing.h"
#include "Rendering/Utils/TextureUploadHelpers.h"
#include "TestDeviceHelper.h"

#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Rendering;
using namespace GameEngine::Engine::Renderer;

namespace
{

uint32 FloatBits(float f)
{
    uint32 u = 0u;
    std::memcpy(&u, &f, sizeof(u));
    return u;
}

class ClusterLODSoftwareRasterTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        m_Device = CreateVulkanDeviceFast();
        if (!m_Device)
            GTEST_SKIP() << "No Vulkan device available";
        ASSERT_TRUE(m_Rasterizer.Initialize(*m_Device));

        m_PointSampler = m_Device->CreateSampler(SamplerDesc::PointClamp("CLODRasterTest.Point"));
        ASSERT_TRUE(m_PointSampler.IsValid());
    }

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
        if (m_PointSampler.IsValid())
            m_Device->DestroySampler(m_PointSampler);
    }

    BufferHandle MakeBuffer(const void* data, uint64 bytes, BufferUsage usage, BufferMemoryUsage mem)
    {
        BufferDesc bd{};
        bd.size = std::max<uint64>(bytes, 16ull);
        bd.usage = static_cast<uint32>(usage);
        bd.memoryUsage = mem;
        const BufferHandle b = m_Device->CreateBuffer(bd);
        m_Buffers.push_back(b);
        if (data && mem == BufferMemoryUsage::Upload)
        {
            void* mapped = m_Device->MapBuffer(b);
            std::memcpy(mapped, data, static_cast<size_t>(bytes));
            m_Device->UnmapBuffer(b);
        }
        return b;
    }

    TextureHandle MakeZeroHzb()
    {
        TextureDesc td{};
        td.width = 4;
        td.height = 4;
        td.mipLevels = 1;
        td.arrayLayers = 1;
        td.format = static_cast<uint32>(TextureFormat::R32_FLOAT);
        td.usage = static_cast<uint32>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
        const TextureHandle t = m_Device->CreateTexture(td);
        m_Textures.push_back(t);
        const std::array<float, 16> zeros{};
        UploadTexture2D(m_Device.get(), t, zeros.data(), 4u, 4u, 4u * sizeof(float), "CLODZeroHzb");
        return t;
    }

    std::unique_ptr<IDevice> m_Device;
    ClusterLODSoftwareRasterizer m_Rasterizer;
    SamplerHandle m_PointSampler;
    std::vector<BufferHandle> m_Buffers;
    std::vector<TextureHandle> m_Textures;
};

TEST_F(ClusterLODSoftwareRasterTest, CullSplitsSmallLargeFrustumAndRequestsMissingPages)
{
    constexpr uint32 kW = 64u;
    constexpr uint32 kH = 64u;
    const Mathematics::Matrix4x4 proj = Mathematics::MakePerspectiveLH_ZO_ReverseZ(1.04719755f, 1.0f, 0.1f, 500.0f);
    const Mathematics::Matrix4x4 view = Mathematics::MakeLookAtLH(
        Mathematics::Vector3(0.0f, 0.0f, 0.0f),
        Mathematics::Vector3(0.0f, 0.0f, 1.0f),
        Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const Mathematics::Matrix4x4 viewProj = proj * view;

    ClusterLODCullViewGPU viewGpu{};
    std::memcpy(viewGpu.viewProj, &viewProj[0][0], sizeof(viewGpu.viewProj));
    ClusterLODSoftwareRasterizer::ExtractReverseZFrustumPlanes(viewProj, viewGpu.frustumPlanes);
    viewGpu.cameraPosAndNear[3] = 0.1f;
    viewGpu.viewportAndError[0] = static_cast<float>(kW);
    viewGpu.viewportAndError[1] = static_cast<float>(kH);
    viewGpu.viewportAndError[2] = 1.5f; // errorThresholdPx
    viewGpu.viewportAndError[3] = proj[1][1] * static_cast<float>(kH) * 0.5f;
    viewGpu.candidateAndHzb[0] = 4u;
    viewGpu.candidateAndHzb[1] = 0u;
    viewGpu.candidateAndHzb[2] = 0u;
    viewGpu.extraParams[0] = kClusterLODSoftwareMaxDiameterPx;

    ClusterLODInstanceGPU inst{}; // identity

    auto encodePage = [](uint32 p) -> float
    {
        float f = 0.0f;
        std::memcpy(&f, &p, sizeof(f));
        return f;
    };

    // 0: Small visible SW cluster (r=0.3m at z=20m -> ~1.7 px diameter < 40 px)
    ClusterLODClusterGPU cSmall{};
    cSmall.boundSphere[2] = 20.0f;
    cSmall.boundSphere[3] = 0.3f;
    cSmall.geomRange[0] = 0u; cSmall.geomRange[1] = 3u; cSmall.geomRange[2] = 0u; cSmall.geomRange[3] = 1u;
    cSmall.lodErrorAndFlags[0] = 0.0f; cSmall.lodErrorAndFlags[1] = 1.0e6f;

    // 1: Large visible HW cluster (r=4.0m at z=6m -> ~74 px diameter > 40 px)
    ClusterLODClusterGPU cLarge{};
    cLarge.boundSphere[2] = 6.0f;
    cLarge.boundSphere[3] = 4.0f;
    cLarge.geomRange[0] = 0u; cLarge.geomRange[1] = 3u; cLarge.geomRange[2] = 0u; cLarge.geomRange[3] = 1u;
    cLarge.lodErrorAndFlags[0] = 0.0f; cLarge.lodErrorAndFlags[1] = 1.0e6f;

    // 2: Frustum culled (behind camera at z=-20m)
    ClusterLODClusterGPU cBehind{};
    cBehind.boundSphere[2] = -20.0f;
    cBehind.boundSphere[3] = 0.5f;
    cBehind.geomRange[1] = 3u; cBehind.geomRange[3] = 1u;

    // 3: Missing children (coarse fallback draws & requests page 2)
    ClusterLODClusterGPU cMissing{};
    cMissing.boundSphere[2] = 15.0f;
    cMissing.boundSphere[3] = 0.3f;
    cMissing.geomRange[1] = 3u; cMissing.geomRange[3] = 1u;
    cMissing.lodErrorAndFlags[0] = 5.0f;
    cMissing.lodErrorAndFlags[1] = 1.0e6f;
    cMissing.lodErrorAndFlags[2] = encodePage(2u);
    cMissing.lodErrorAndFlags[3] = encodePage(kClusterLODFlagChildrenMissing);

    const std::vector<ClusterLODClusterGPU> clusters = {cSmall, cLarge, cBehind, cMissing};
    const std::vector<ClusterLODVisibleClusterGPU> candidates = {
        {0u, 0u, 0u, 0u},
        {0u, 1u, 0u, 0u},
        {0u, 2u, 0u, 0u},
        {0u, 3u, 0u, 0u},
    };
    constexpr uint32 kVisibleCap = 16u;
    ClusterLODCullStateGPU initState{};
    initState.visibleCapacity = kVisibleCap;
    const std::vector<ClusterLODVisibleClusterGPU> zeroVis(kVisibleCap);
    const std::vector<uint32> zeroReqs(4u, 0u);

    const BufferHandle viewBuf = MakeBuffer(&viewGpu, sizeof(viewGpu), BufferUsage::Uniform, BufferMemoryUsage::Upload);
    const BufferHandle instBuf = MakeBuffer(&inst, sizeof(inst), BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle clusBuf = MakeBuffer(clusters.data(), clusters.size() * sizeof(ClusterLODClusterGPU),
                                            BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle candBuf = MakeBuffer(candidates.data(), candidates.size() * sizeof(ClusterLODVisibleClusterGPU),
                                            BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle stateBuf = MakeBuffer(&initState, sizeof(initState), BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle visBuf = MakeBuffer(zeroVis.data(), zeroVis.size() * sizeof(ClusterLODVisibleClusterGPU),
                                           BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle retryBuf = MakeBuffer(zeroVis.data(), zeroVis.size() * sizeof(ClusterLODVisibleClusterGPU),
                                             BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle reqBuf = MakeBuffer(zeroReqs.data(), zeroReqs.size() * sizeof(uint32),
                                           BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle stateReadback = m_Device->CreateReadbackBuffer(sizeof(ClusterLODCullStateGPU));
    const BufferHandle reqReadback = m_Device->CreateReadbackBuffer(4u * sizeof(uint32));
    m_Buffers.push_back(stateReadback);
    m_Buffers.push_back(reqReadback);

    ClusterLODSoftwareRasterInputs inputs{};
    inputs.ViewBuffer = viewBuf;
    inputs.InstancesBuffer = instBuf;
    inputs.InstancesSize = sizeof(inst);
    inputs.ClustersBuffer = clusBuf;
    inputs.ClustersSize = clusters.size() * sizeof(ClusterLODClusterGPU);
    inputs.CandidatesBuffer = candBuf;
    inputs.CandidatesSize = candidates.size() * sizeof(ClusterLODVisibleClusterGPU);
    inputs.StateBuffer = stateBuf;
    inputs.VisibleBuffer = visBuf;
    inputs.VisibleSize = zeroVis.size() * sizeof(ClusterLODVisibleClusterGPU);
    inputs.RetryBuffer = retryBuf;
    inputs.RetrySize = inputs.VisibleSize;
    inputs.PageRequestsBuffer = reqBuf;
    inputs.PageRequestsSize = 4u * sizeof(uint32);
    inputs.HzbTexture = MakeZeroHzb();
    inputs.HzbSampler = m_PointSampler;
    inputs.CandidateCount = 4u;

    auto cl = m_Device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    m_Rasterizer.RecordCull(*cl, inputs);
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(stateBuf, ResourceState::UnorderedAccess, ResourceState::CopySource));
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(reqBuf, ResourceState::UnorderedAccess, ResourceState::CopySource));
    cl->CopyBuffer(stateBuf, stateReadback, sizeof(ClusterLODCullStateGPU));
    cl->CopyBuffer(reqBuf, reqReadback, 4u * sizeof(uint32));
    cl->End();
    m_Device->ExecuteCommandLists({cl.get()});
    m_Device->WaitForIdle();

    const auto* st = static_cast<const ClusterLODCullStateGPU*>(m_Device->MapBuffer(stateReadback));
    ASSERT_NE(st, nullptr);
    EXPECT_EQ(st->swCount, 2u); // cSmall + cMissing
    EXPECT_EQ(st->hwCount, 1u); // cLarge
    EXPECT_EQ(st->droppedCount, 0u);
    EXPECT_EQ(st->selectedTriangles, 3u);
    m_Device->UnmapBuffer(stateReadback);

    const auto* reqs = static_cast<const uint32*>(m_Device->MapBuffer(reqReadback));
    ASSERT_NE(reqs, nullptr);
    EXPECT_EQ(reqs[0], 0u);
    EXPECT_GE(reqs[2], 2u);
    m_Device->UnmapBuffer(reqReadback);
}

TEST_F(ClusterLODSoftwareRasterTest, RasterSWAndResolveWriteNearestReverseZDepthAndNormalUv)
{
    constexpr uint32 kW = 64u;
    constexpr uint32 kH = 64u;
    const Mathematics::Matrix4x4 proj = Mathematics::MakePerspectiveLH_ZO_ReverseZ(1.04719755f, 1.0f, 0.1f, 500.0f);
    const Mathematics::Matrix4x4 view = Mathematics::MakeLookAtLH(
        Mathematics::Vector3(0.0f, 0.0f, 0.0f),
        Mathematics::Vector3(0.0f, 0.0f, 1.0f),
        Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const Mathematics::Matrix4x4 viewProj = proj * view;

    ClusterLODCullViewGPU viewGpu{};
    std::memcpy(viewGpu.viewProj, &viewProj[0][0], sizeof(viewGpu.viewProj));
    ClusterLODSoftwareRasterizer::ExtractReverseZFrustumPlanes(viewProj, viewGpu.frustumPlanes);
    viewGpu.cameraPosAndNear[3] = 0.1f;
    viewGpu.viewportAndError[0] = static_cast<float>(kW);
    viewGpu.viewportAndError[1] = static_cast<float>(kH);
    viewGpu.viewportAndError[2] = 10.0f;
    viewGpu.viewportAndError[3] = proj[1][1] * static_cast<float>(kH) * 0.5f;
    viewGpu.candidateAndHzb[0] = 2u;
    viewGpu.extraParams[0] = kClusterLODSoftwareMaxDiameterPx;

    ClusterLODInstanceGPU inst{};
    inst.boundsScaleFlags[1] = 1.0f; // two-sided

    // Two overlapping SW triangles centered on screen:
    // Cluster 0 (farther, z=20m, normal +Y, uv=(0.25, 0.75))
    // Cluster 1 (nearer, z=12m, normal -Z, uv=(0.8, 0.2)) covering a subset in the center.
    ClusterLODClusterGPU cFar{};
    cFar.boundSphere[2] = 20.0f; cFar.boundSphere[3] = 2.5f;
    cFar.geomRange[0] = 0u; cFar.geomRange[1] = 3u; cFar.geomRange[2] = 0u; cFar.geomRange[3] = 1u;
    cFar.lodErrorAndFlags[0] = 0.0f; cFar.lodErrorAndFlags[1] = 1.0e6f;

    ClusterLODClusterGPU cNear{};
    cNear.boundSphere[2] = 12.0f; cNear.boundSphere[3] = 1.2f;
    cNear.geomRange[0] = 3u; cNear.geomRange[1] = 3u; cNear.geomRange[2] = 3u; cNear.geomRange[3] = 1u;
    cNear.lodErrorAndFlags[0] = 0.0f; cNear.lodErrorAndFlags[1] = 1.0e6f;

    const std::vector<ClusterLODVertexGPU> vertices = {
        // Far triangle (z=20) spanning ~[-2.5, 2.5] around center
        {{-2.5f, -2.5f, 20.0f, 0.25f}, {0.0f, 1.0f, 0.0f, 0.75f}},
        {{ 2.5f, -2.5f, 20.0f, 0.25f}, {0.0f, 1.0f, 0.0f, 0.75f}},
        {{ 0.0f,  2.5f, 20.0f, 0.25f}, {0.0f, 1.0f, 0.0f, 0.75f}},
        // Near triangle (z=12) spanning center
        {{-1.0f, -1.0f, 12.0f, 0.80f}, {0.0f, 0.0f, -1.0f, 0.20f}},
        {{ 1.0f, -1.0f, 12.0f, 0.80f}, {0.0f, 0.0f, -1.0f, 0.20f}},
        {{ 0.0f,  1.0f, 12.0f, 0.80f}, {0.0f, 0.0f, -1.0f, 0.20f}},
    };
    const std::vector<uint32> indices = {0u, 1u, 2u, 0u, 1u, 2u};
    const std::vector<ClusterLODClusterGPU> clusters = {cFar, cNear};
    const std::vector<ClusterLODVisibleClusterGPU> candidates = {{0u, 0u, 0u, 0u}, {0u, 1u, 0u, 0u}};
    ClusterLODCullStateGPU initState{};
    initState.visibleCapacity = 8u;
    const std::vector<ClusterLODVisibleClusterGPU> zeroVis(8u);
    const std::vector<uint32> zeroVisData(static_cast<size_t>(kW) * kH * 2u, 0u);
    const std::vector<uint32> zeroReqs(4u, 0u);

    auto createOutTex = [&](TextureFormat fmt) -> TextureHandle
    {
        TextureDesc td{};
        td.width = kW; td.height = kH; td.mipLevels = 1; td.arrayLayers = 1;
        td.format = static_cast<uint32>(fmt);
        td.usage = static_cast<uint32>(TextureUsage::UnorderedAccess | TextureUsage::TransferSrc |
                                          TextureUsage::ShaderResource);
        const TextureHandle t = m_Device->CreateTexture(td);
        m_Textures.push_back(t);
        return t;
    };
    const TextureHandle depthOut = createOutTex(TextureFormat::R32_FLOAT);
    const TextureHandle normUvOut = createOutTex(TextureFormat::R16G16B16A16_FLOAT);

    const BufferHandle viewBuf = MakeBuffer(&viewGpu, sizeof(viewGpu), BufferUsage::Uniform, BufferMemoryUsage::Upload);
    const BufferHandle instBuf = MakeBuffer(&inst, sizeof(inst), BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle clusBuf = MakeBuffer(clusters.data(), clusters.size() * sizeof(ClusterLODClusterGPU),
                                            BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle candBuf = MakeBuffer(candidates.data(), candidates.size() * sizeof(ClusterLODVisibleClusterGPU),
                                            BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle vertBuf = MakeBuffer(vertices.data(), vertices.size() * sizeof(ClusterLODVertexGPU),
                                            BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle idxBuf = MakeBuffer(indices.data(), indices.size() * sizeof(uint32),
                                           BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle stateBuf = MakeBuffer(&initState, sizeof(initState), BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle visListBuf = MakeBuffer(zeroVis.data(), zeroVis.size() * sizeof(ClusterLODVisibleClusterGPU),
                                               BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle retryBuf = MakeBuffer(zeroVis.data(), zeroVis.size() * sizeof(ClusterLODVisibleClusterGPU),
                                             BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle reqBuf = MakeBuffer(zeroReqs.data(), zeroReqs.size() * sizeof(uint32),
                                           BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle visDataBuf = MakeBuffer(zeroVisData.data(), zeroVisData.size() * sizeof(uint32),
                                               BufferUsage::Storage, BufferMemoryUsage::Upload);

    const BufferHandle depthReadback = m_Device->CreateReadbackBuffer(static_cast<uint64>(kW) * kH * sizeof(float));
    const BufferHandle normUvReadback = m_Device->CreateReadbackBuffer(static_cast<uint64>(kW) * kH * 4u * sizeof(uint16));
    m_Buffers.push_back(depthReadback);
    m_Buffers.push_back(normUvReadback);

    ClusterLODSoftwareRasterInputs inputs{};
    inputs.ViewBuffer = viewBuf;
    inputs.InstancesBuffer = instBuf;
    inputs.InstancesSize = sizeof(inst);
    inputs.ClustersBuffer = clusBuf;
    inputs.ClustersSize = clusters.size() * sizeof(ClusterLODClusterGPU);
    inputs.CandidatesBuffer = candBuf;
    inputs.CandidatesSize = candidates.size() * sizeof(ClusterLODVisibleClusterGPU);
    inputs.VerticesBuffer = vertBuf;
    inputs.VerticesSize = vertices.size() * sizeof(ClusterLODVertexGPU);
    inputs.IndicesBuffer = idxBuf;
    inputs.IndicesSize = indices.size() * sizeof(uint32);
    inputs.StateBuffer = stateBuf;
    inputs.VisibleBuffer = visListBuf;
    inputs.VisibleSize = zeroVis.size() * sizeof(ClusterLODVisibleClusterGPU);
    inputs.RetryBuffer = retryBuf;
    inputs.RetrySize = inputs.VisibleSize;
    inputs.PageRequestsBuffer = reqBuf;
    inputs.PageRequestsSize = zeroReqs.size() * sizeof(uint32);
    inputs.VisBuffer = visDataBuf;
    inputs.VisBufferSize = zeroVisData.size() * sizeof(uint32);
    inputs.HzbTexture = MakeZeroHzb();
    inputs.HzbSampler = m_PointSampler;
    inputs.OutDepthTexture = depthOut;
    inputs.OutNormalUvTexture = normUvOut;
    inputs.CandidateCount = 2u;
    inputs.MaxSwWorkgroups = 2u;
    inputs.Width = kW;
    inputs.Height = kH;

    auto cl = m_Device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    cl->Barrier(ResourceBarrier::CreateTextureBarrier(depthOut, ResourceState::Undefined, ResourceState::UnorderedAccess));
    cl->Barrier(ResourceBarrier::CreateTextureBarrier(normUvOut, ResourceState::Undefined, ResourceState::UnorderedAccess));
    m_Rasterizer.RecordCull(*cl, inputs);
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(stateBuf, ResourceState::UnorderedAccess, ResourceState::ShaderResource));
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(visListBuf, ResourceState::UnorderedAccess, ResourceState::ShaderResource));
    m_Rasterizer.RecordSoftwareRasterPass(*cl, inputs, 0u); // Depth atomicMax pass
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(visDataBuf, ResourceState::UnorderedAccess, ResourceState::UnorderedAccess));
    m_Rasterizer.RecordSoftwareRasterPass(*cl, inputs, 1u); // ID stamp pass
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(visDataBuf, ResourceState::UnorderedAccess, ResourceState::ShaderResource));
    m_Rasterizer.RecordResolve(*cl, inputs);
    cl->Barrier(ResourceBarrier::CreateTextureBarrier(depthOut, ResourceState::UnorderedAccess, ResourceState::CopySource));
    cl->Barrier(ResourceBarrier::CreateTextureBarrier(normUvOut, ResourceState::UnorderedAccess, ResourceState::CopySource));
    cl->CopyTextureSubresourceToBuffer(depthOut, 0u, 0u, depthReadback, kW, kH);
    cl->CopyTextureSubresourceToBuffer(normUvOut, 0u, 0u, normUvReadback, kW, kH);
    cl->End();
    m_Device->ExecuteCommandLists({cl.get()});
    m_Device->WaitForIdle();

    const auto* depths = static_cast<const float*>(m_Device->MapBuffer(depthReadback));
    const auto* halves = static_cast<const uint16*>(m_Device->MapBuffer(normUvReadback));
    ASSERT_NE(depths, nullptr);
    ASSERT_NE(halves, nullptr);

    // Background corner pixel remains 0.
    EXPECT_FLOAT_EQ(depths[0], 0.0f);

    // Center pixel (32, 32) is covered by the NEAR triangle (z=12 -> Reverse-Z depth ~ 0.1/12 > z=20).
    const size_t cPx = 32u * kW + 32u;
    const float expectedNearDepth = (proj[2].z * 12.0f + proj[3].z) / 12.0f;
    EXPECT_NEAR(depths[cPx], expectedNearDepth, 1.0e-3f);
    EXPECT_NEAR(glm::unpackHalf1x16(halves[cPx * 4u + 2u]), 0.80f, 0.02f);
    EXPECT_NEAR(glm::unpackHalf1x16(halves[cPx * 4u + 3u]), 0.20f, 0.02f);

    m_Device->UnmapBuffer(normUvReadback);
    m_Device->UnmapBuffer(depthReadback);
}

TEST(ClusterLODSoftwareRasterPrewarmTest, RequestPipelinesAheadWarmsAllComputePipelinesWithoutBlocking)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";
    {
        GameEngine::Testing::HeldPipelineBuilds held(
            *device, GameEngine::Testing::HeldPipelineBuilds::BlockingBuilds::RunAndCount);
        ClusterLODSoftwareRasterizer rasterizer;
        ASSERT_TRUE(rasterizer.Initialize(*device));
        EXPECT_EQ(held.TakeBlockingCount(), 0u);

        const std::set<std::string> warmBefore =
            GameEngine::Testing::HeldPipelineBuilds::WarmComputePipelineNames(*device);
        rasterizer.RequestPipelinesAhead();
        EXPECT_EQ(held.TakeBlockingCount(), 0u);
        const size_t scheduled = held.RunAll();
        EXPECT_GE(scheduled, 5u);

        const std::set<std::string> warmAfter =
            GameEngine::Testing::HeldPipelineBuilds::WarmComputePipelineNames(*device);
        for (const char* expectedName : {"ClusterLOD_DagTraverse", "ClusterLOD_BuildIndirect",
                                         "ClusterLOD_Cull", "ClusterLOD_RasterSW", "ClusterLOD_VisResolve"})
        {
            EXPECT_FALSE(warmBefore.contains(expectedName)) << expectedName << " was already warm";
            EXPECT_TRUE(warmAfter.contains(expectedName)) << expectedName << " was not warmed ahead";
        }
        rasterizer.Shutdown();
    }
    device->Shutdown();
}

TEST(ClusterLODSoftwareRasterNodeTests, NodeRegisteredInEngineNodeRegistry)
{
    Engine::Renderer::Pipeline::RenderPipelineNodeRegistry registry;
    Engine::Renderer::Pipeline::Nodes::RegisterEngineNodeTypes(registry);
    const auto* info = registry.Find("ClusterLODSoftwareRaster");
    ASSERT_NE(info, nullptr);
    auto node = info->factory();
    ASSERT_NE(node, nullptr);
    EXPECT_STREQ(node->GetTypeName(), "ClusterLODSoftwareRaster");
}

TEST_F(ClusterLODSoftwareRasterTest, DagTraverseIndirectCullSwRasterAndMissingPageRequests)
{
    if (!IsMeshLODGenerationAvailable())
        GTEST_SKIP() << "meshoptimizer not compiled in";

    Mesh grid = Testing::MakeClusterLODGrid();
    grid.MaterialIndex = 0;
    for (auto& v : grid.Vertices)
    {
        v.Position[0] -= 24.0f;
        v.Position[1] = std::sin(v.Position[0] * 0.21f) * std::sin(v.Position[2] * 0.19f);
        v.Position[2] -= 24.0f;
    }

    const GameEngine::TestUtils::ScopedTempDir dir(
        GameEngine::TestUtils::MakeUniqueTempDirectory("clod_gpu_dag_test"));
    ModelAsset source(GUID::Generate(), dir.Path() / "absent.obj");
    source.SetMeshesForTest({std::move(grid)});

    const std::filesystem::path modelPath = dir.Path() / "grid.gecluster";
    MeshClusterLODConfig cfg{};
    cfg.MeshletsPerGroup = 4u;
    cfg.ResidentRatio = 0.25f;
    cfg.ResidentRelativeError = 0.005f;
    String error;
    ASSERT_TRUE(CookMeshClusterLODAsset(source, modelPath, cfg, error)) << error;

    ModelAsset cookedModel(GUID::Generate(), modelPath);
    ASSERT_TRUE(cookedModel.Load());
    const auto manifest = cookedModel.GetClusterLODManifest();
    ASSERT_NE(manifest, nullptr);
    ASSERT_FALSE(manifest->Meshes.empty());
    ASSERT_FALSE(cookedModel.GetMeshes().empty());

    // 1. Without resident fine units, GPU DAG traversal requests missing pages and emits coarse fallback.
    ClusterLODGpuHierarchy fallbackHier{};
    ASSERT_TRUE(BuildClusterLODGpuHierarchy(*manifest, 0u, cookedModel.GetMeshes()[0], {}, fallbackHier));
    ASSERT_TRUE(fallbackHier.Valid());
    ASSERT_GE(fallbackHier.Nodes.size(), 2u);

    constexpr uint32 kW = 64u;
    constexpr uint32 kH = 64u;
    const Mathematics::Matrix4x4 view =
        Mathematics::MakeLookAtLH(Mathematics::Vector3(0.0f, 18.0f, 28.0f),
                                  Mathematics::Vector3(0.0f, 0.0f, 0.0f),
                                  Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const Mathematics::Matrix4x4 proj = Mathematics::MakePerspectiveLH_ZO_ReverseZ(
        60.0f * 3.14159265f / 180.0f, 1.0f, 0.1f, 500.0f);
    const Mathematics::Matrix4x4 viewProj = proj * view;

    ClusterLODCullViewGPU viewGpu{};
    std::memcpy(viewGpu.viewProj, viewProj.Data(), sizeof(viewGpu.viewProj));
    ClusterLODSoftwareRasterizer::ExtractReverseZFrustumPlanes(viewProj, viewGpu.frustumPlanes);
    viewGpu.cameraPosAndNear[0] = 0.0f;
    viewGpu.cameraPosAndNear[1] = 18.0f;
    viewGpu.cameraPosAndNear[2] = 28.0f;
    viewGpu.cameraPosAndNear[3] = 0.1f;
    viewGpu.viewportAndError[0] = static_cast<float>(kW);
    viewGpu.viewportAndError[1] = static_cast<float>(kH);
    viewGpu.viewportAndError[2] = 0.01f; // aggressive refinement to trigger missing page requests
    viewGpu.viewportAndError[3] = std::abs(proj[1][1]) * 0.5f * static_cast<float>(kH);
    viewGpu.candidateAndHzb[0] = 0u;
    viewGpu.candidateAndHzb[3] = 1u;
    viewGpu.extraParams[0] = kClusterLODSoftwareMaxDiameterPx;
    const uint32 groupsPerInst = manifest->Meshes[0].GroupCount;
    std::memcpy(&viewGpu.extraParams[1], &groupsPerInst, sizeof(uint32));

    ClusterLODInstanceGPU inst{};
    const uint32 cap = 1024u;
    const std::vector<ClusterLODDagQueueItemGPU> rootSeed = {{0u, fallbackHier.RootNodeIndex, 0u, 0u}};
    const std::vector<ClusterLODDagQueueItemGPU> zeroQueue(cap);
    const std::vector<ClusterLODVisibleClusterGPU> zeroVis(cap);
    const std::vector<uint32> zeroReqs(std::max(fallbackHier.PageCount, 4u), 0u);
    const std::vector<uint32> zeroVisited(std::max(groupsPerInst, 4u), 0u);
    const std::vector<ClusterLODDrawIndexedIndirectGPU> zeroHwDraws(cap);
    const std::vector<uint32> zeroVisBuf(kW * kH * 2u, 0u);

    ClusterLODDagStateGPU initDag{};
    initDag.inCount = 1u;
    initDag.maxQueueCapacity = cap;
    initDag.maxCandidateCapacity = cap;
    initDag.maxRetryCapacity = cap;

    ClusterLODCullStateGPU initCull{};
    initCull.visibleCapacity = cap;

    ClusterLODIndirectArgsGPU initInd{};

    const BufferHandle viewBuf = MakeBuffer(&viewGpu, sizeof(viewGpu), BufferUsage::Uniform, BufferMemoryUsage::Upload);
    const BufferHandle instBuf = MakeBuffer(&inst, sizeof(inst), BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle nodeBuf = MakeBuffer(fallbackHier.Nodes.data(),
                                            fallbackHier.Nodes.size() * sizeof(ClusterLODNodeGPU),
                                            BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle clusBuf = MakeBuffer(fallbackHier.Clusters.data(),
                                            fallbackHier.Clusters.size() * sizeof(ClusterLODClusterGPU),
                                            BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle vertBuf = MakeBuffer(fallbackHier.Vertices.data(),
                                            fallbackHier.Vertices.size() * sizeof(ClusterLODVertexGPU),
                                            BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle idxBuf = MakeBuffer(fallbackHier.Indices.data(),
                                           fallbackHier.Indices.size() * sizeof(uint32),
                                           BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle qABuf = MakeBuffer(zeroQueue.data(), cap * sizeof(ClusterLODDagQueueItemGPU),
                                          BufferUsage::Storage, BufferMemoryUsage::Upload);
    {
        void* p = m_Device->MapBuffer(qABuf);
        std::memcpy(p, rootSeed.data(), sizeof(ClusterLODDagQueueItemGPU));
        m_Device->UnmapBuffer(qABuf);
    }
    const BufferHandle qBBuf = MakeBuffer(zeroQueue.data(), cap * sizeof(ClusterLODDagQueueItemGPU),
                                          BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle candBuf = MakeBuffer(zeroVis.data(), cap * sizeof(ClusterLODVisibleClusterGPU),
                                            BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle visListBuf = MakeBuffer(zeroVis.data(), cap * sizeof(ClusterLODVisibleClusterGPU),
                                               BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle retryBuf = MakeBuffer(zeroVis.data(), cap * sizeof(ClusterLODVisibleClusterGPU),
                                             BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle reqBuf = MakeBuffer(zeroReqs.data(), zeroReqs.size() * sizeof(uint32),
                                           BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle visitedBuf = MakeBuffer(zeroVisited.data(), zeroVisited.size() * sizeof(uint32),
                                               BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle visDataBuf = MakeBuffer(zeroVisBuf.data(), zeroVisBuf.size() * sizeof(uint32),
                                               BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle dagStateBuf = MakeBuffer(&initDag, sizeof(initDag), BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle cullStateBuf = MakeBuffer(&initCull, sizeof(initCull), BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle indBuf = MakeBuffer(&initInd, sizeof(initInd),
                                           static_cast<BufferUsage>(uint32(BufferUsage::Storage) | uint32(BufferUsage::Indirect)),
                                           BufferMemoryUsage::Upload);
    const BufferHandle hwDrawsBuf = MakeBuffer(zeroHwDraws.data(),
                                               zeroHwDraws.size() * sizeof(ClusterLODDrawIndexedIndirectGPU),
                                               static_cast<BufferUsage>(uint32(BufferUsage::Storage) | uint32(BufferUsage::Indirect)),
                                               BufferMemoryUsage::Upload);

    const BufferHandle indReadback = m_Device->CreateReadbackBuffer(sizeof(ClusterLODIndirectArgsGPU));
    const BufferHandle cullReadback = m_Device->CreateReadbackBuffer(sizeof(ClusterLODCullStateGPU));
    const BufferHandle reqReadback = m_Device->CreateReadbackBuffer(zeroReqs.size() * sizeof(uint32));
    const BufferHandle hwReadback = m_Device->CreateReadbackBuffer(cap * sizeof(ClusterLODDrawIndexedIndirectGPU));
    m_Buffers.insert(m_Buffers.end(), {indReadback, cullReadback, reqReadback, hwReadback});

    auto mkTex = [&](TextureFormat fmt)
    {
        TextureDesc td{};
        td.width = kW;
        td.height = kH;
        td.mipLevels = 1;
        td.arrayLayers = 1;
        td.format = static_cast<uint32>(fmt);
        td.usage = static_cast<uint32>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource |
                                       TextureUsage::TransferSrc);
        const TextureHandle t = m_Device->CreateTexture(td);
        m_Textures.push_back(t);
        return t;
    };
    const TextureHandle depthOut = mkTex(TextureFormat::R32_FLOAT);
    const TextureHandle normUvOut = mkTex(TextureFormat::R16G16B16A16_FLOAT);

    ClusterLODSoftwareRasterInputs rin{};
    rin.ViewBuffer = viewBuf;
    rin.InstancesBuffer = instBuf;
    rin.InstancesSize = sizeof(inst);
    rin.ClustersBuffer = clusBuf;
    rin.ClustersSize = fallbackHier.Clusters.size() * sizeof(ClusterLODClusterGPU);
    rin.CandidatesBuffer = candBuf;
    rin.CandidatesSize = cap * sizeof(ClusterLODVisibleClusterGPU);
    rin.VerticesBuffer = vertBuf;
    rin.VerticesSize = fallbackHier.Vertices.size() * sizeof(ClusterLODVertexGPU);
    rin.IndicesBuffer = idxBuf;
    rin.IndicesSize = fallbackHier.Indices.size() * sizeof(uint32);
    rin.StateBuffer = cullStateBuf;
    rin.VisibleBuffer = visListBuf;
    rin.VisibleSize = cap * sizeof(ClusterLODVisibleClusterGPU);
    rin.RetryBuffer = retryBuf;
    rin.RetrySize = rin.VisibleSize;
    rin.PageRequestsBuffer = reqBuf;
    rin.PageRequestsSize = zeroReqs.size() * sizeof(uint32);
    rin.VisBuffer = visDataBuf;
    rin.VisBufferSize = zeroVisBuf.size() * sizeof(uint32);
    rin.HzbTexture = MakeZeroHzb();
    rin.HzbSampler = m_PointSampler;
    rin.OutDepthTexture = depthOut;
    rin.OutNormalUvTexture = normUvOut;
    rin.Width = kW;
    rin.Height = kH;

    ClusterLODBuildIndirectInputs bin{};
    bin.DagStateBuffer = dagStateBuf;
    bin.CullStateBuffer = cullStateBuf;
    bin.ClustersBuffer = clusBuf;
    bin.ClustersSize = rin.ClustersSize;
    bin.VisibleBuffer = visListBuf;
    bin.VisibleSize = rin.VisibleSize;
    bin.IndirectArgsBuffer = indBuf;
    bin.HwDrawsOutBuffer = hwDrawsBuf;
    bin.HwDrawsOutSize = zeroHwDraws.size() * sizeof(ClusterLODDrawIndexedIndirectGPU);

    auto cl = m_Device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    cl->Barrier(ResourceBarrier::CreateTextureBarrier(depthOut, ResourceState::Undefined, ResourceState::UnorderedAccess));
    cl->Barrier(ResourceBarrier::CreateTextureBarrier(normUvOut, ResourceState::Undefined, ResourceState::UnorderedAccess));

    for (uint32 lvl = 0u; lvl <= fallbackHier.MaxDepth; ++lvl)
    {
        ClusterLODDagTraverseInputs din{};
        din.ViewBuffer = viewBuf;
        din.InstancesBuffer = instBuf;
        din.InstancesSize = sizeof(inst);
        din.NodesBuffer = nodeBuf;
        din.NodesSize = fallbackHier.Nodes.size() * sizeof(ClusterLODNodeGPU);
        din.QueueInBuffer = (lvl & 1u) == 0u ? qABuf : qBBuf;
        din.QueueInSize = cap * sizeof(ClusterLODDagQueueItemGPU);
        din.HzbTexture = rin.HzbTexture;
        din.HzbSampler = m_PointSampler;
        din.DagStateBuffer = dagStateBuf;
        din.QueueOutBuffer = (lvl & 1u) == 0u ? qBBuf : qABuf;
        din.QueueOutSize = din.QueueInSize;
        din.CandidatesOutBuffer = candBuf;
        din.CandidatesOutSize = rin.CandidatesSize;
        din.PageRequestsBuffer = reqBuf;
        din.PageRequestsSize = rin.PageRequestsSize;
        din.VisitedNodesBuffer = visitedBuf;
        din.VisitedNodesSize = zeroVisited.size() * sizeof(uint32);

        if (lvl == 0u)
            m_Rasterizer.RecordDagTraverse(*cl, din, 1u);
        else
            m_Rasterizer.RecordDagTraverseIndirect(*cl, din, indBuf,
                                                   offsetof(ClusterLODIndirectArgsGPU, dagDispatch));

        cl->Barrier(ResourceBarrier::CreateBufferBarrier(dagStateBuf, ResourceState::UnorderedAccess, ResourceState::UnorderedAccess));
        cl->Barrier(ResourceBarrier::CreateBufferBarrier(candBuf, ResourceState::UnorderedAccess, ResourceState::ShaderResource));
        m_Rasterizer.RecordBuildIndirect(*cl, bin, 0u, 1u);
        cl->Barrier(ResourceBarrier::CreateBufferBarrier(indBuf, ResourceState::UnorderedAccess, ResourceState::IndirectArgs));
    }

    cl->Barrier(ResourceBarrier::CreateBufferBarrier(cullStateBuf, ResourceState::UnorderedAccess, ResourceState::UnorderedAccess));
    m_Rasterizer.RecordCullIndirect(*cl, rin, indBuf, offsetof(ClusterLODIndirectArgsGPU, cullDispatch));
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(cullStateBuf, ResourceState::UnorderedAccess, ResourceState::UnorderedAccess));
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(visListBuf, ResourceState::UnorderedAccess, ResourceState::ShaderResource));
    m_Rasterizer.RecordBuildIndirect(*cl, bin, 1u, cap);
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(indBuf, ResourceState::UnorderedAccess, ResourceState::IndirectArgs));
    m_Rasterizer.RecordSoftwareRasterPassIndirect(*cl, rin, 0u, indBuf,
                                                  offsetof(ClusterLODIndirectArgsGPU, swDispatch));
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(visDataBuf, ResourceState::UnorderedAccess, ResourceState::UnorderedAccess));
    m_Rasterizer.RecordSoftwareRasterPassIndirect(*cl, rin, 1u, indBuf,
                                                  offsetof(ClusterLODIndirectArgsGPU, swDispatch));
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(visDataBuf, ResourceState::UnorderedAccess, ResourceState::ShaderResource));
    m_Rasterizer.RecordResolve(*cl, rin);

    cl->Barrier(ResourceBarrier::CreateBufferBarrier(indBuf, ResourceState::IndirectArgs, ResourceState::CopySource));
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(cullStateBuf, ResourceState::UnorderedAccess, ResourceState::CopySource));
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(reqBuf, ResourceState::UnorderedAccess, ResourceState::CopySource));
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(hwDrawsBuf, ResourceState::UnorderedAccess, ResourceState::CopySource));
    cl->CopyBuffer(indBuf, indReadback, sizeof(ClusterLODIndirectArgsGPU));
    cl->CopyBuffer(cullStateBuf, cullReadback, sizeof(ClusterLODCullStateGPU));
    cl->CopyBuffer(reqBuf, reqReadback, zeroReqs.size() * sizeof(uint32));
    cl->CopyBuffer(hwDrawsBuf, hwReadback, cap * sizeof(ClusterLODDrawIndexedIndirectGPU));
    cl->End();
    m_Device->ExecuteCommandLists({cl.get()});
    m_Device->WaitForIdle();

    const auto* st = static_cast<const ClusterLODCullStateGPU*>(m_Device->MapBuffer(cullReadback));
    const auto* ind = static_cast<const ClusterLODIndirectArgsGPU*>(m_Device->MapBuffer(indReadback));
    const auto* reqs = static_cast<const uint32*>(m_Device->MapBuffer(reqReadback));
    const auto* hwCmds = static_cast<const ClusterLODDrawIndexedIndirectGPU*>(m_Device->MapBuffer(hwReadback));
    ASSERT_NE(st, nullptr);
    ASSERT_NE(ind, nullptr);
    ASSERT_NE(reqs, nullptr);
    ASSERT_NE(hwCmds, nullptr);

    EXPECT_GT(st->gpuCandidateCount, 0u);
    EXPECT_GT(st->swCount + st->hwCount, 0u);
    EXPECT_EQ(st->droppedCount, 0u);
    EXPECT_EQ(ind->swDispatch[0], st->swCount);
    EXPECT_EQ(ind->hwCounts[0], st->hwCount);
    EXPECT_EQ(ind->meshTaskDispatch[0], (st->hwCount + 31u) / 32u);

    for (uint32 i = 0u; i < st->hwCount; ++i)
    {
        EXPECT_GT(hwCmds[i].indexCount, 0u);
        EXPECT_EQ(hwCmds[i].indexCount % 3u, 0u);
        EXPECT_EQ(hwCmds[i].instanceCount, 1u);
    }

    uint32 maxReq = 0u;
    for (size_t i = 0u; i < zeroReqs.size(); ++i)
        maxReq = std::max(maxReq, reqs[i]);
    EXPECT_GE(maxReq, 2u) << "missing child page should emit >= GE_CLOD_REQUEST_LOWEST_LOAD";

    m_Device->UnmapBuffer(hwReadback);
    m_Device->UnmapBuffer(reqReadback);
    m_Device->UnmapBuffer(indReadback);
    m_Device->UnmapBuffer(cullReadback);
}

TEST_F(ClusterLODSoftwareRasterTest, CompressedMeshletDecodeMatchesUncompressedSoftwareRaster)
{
    if (!IsMeshLODGenerationAvailable())
        GTEST_SKIP() << "meshoptimizer not compiled in";

    Mesh grid = Testing::MakeClusterLODGrid();
    grid.MaterialIndex = 0;
    for (auto& v : grid.Vertices)
    {
        v.Position[0] -= 24.0f;
        v.Position[1] = std::sin(v.Position[0] * 0.21f) * std::sin(v.Position[2] * 0.19f);
        v.Position[2] -= 24.0f;
    }

    const GameEngine::TestUtils::ScopedTempDir dir(
        GameEngine::TestUtils::MakeUniqueTempDirectory("clod_compressed_decode_test"));
    ModelAsset source(GUID::Generate(), dir.Path() / "absent.obj");
    source.SetMeshesForTest({std::move(grid)});

    const std::filesystem::path modelPath = dir.Path() / "grid.gecluster";
    MeshClusterLODConfig cfg{};
    cfg.MeshletsPerGroup = 4u;
    cfg.ResidentRatio = 0.5f;
    cfg.ResidentRelativeError = 0.01f;
    String error;
    ASSERT_TRUE(CookMeshClusterLODAsset(source, modelPath, cfg, error)) << error;

    ModelAsset cookedModel(GUID::Generate(), modelPath);
    ASSERT_TRUE(cookedModel.Load());
    const auto manifest = cookedModel.GetClusterLODManifest();
    ASSERT_NE(manifest, nullptr);
    ASSERT_FALSE(cookedModel.GetMeshes().empty());

    ClusterLODGpuHierarchy hier{};
    ASSERT_TRUE(BuildClusterLODGpuHierarchy(*manifest, 0u, cookedModel.GetMeshes()[0], {}, hier));
    ASSERT_TRUE(hier.Valid());
    ASSERT_EQ(hier.Compressed.Descriptors.size(), hier.Clusters.size());
    ASSERT_FALSE(hier.Compressed.WordStream.empty());

    constexpr uint32 kW = 64u;
    constexpr uint32 kH = 64u;
    const Mathematics::Matrix4x4 view =
        Mathematics::MakeLookAtLH(Mathematics::Vector3(0.0f, 18.0f, 28.0f),
                                  Mathematics::Vector3(0.0f, 0.0f, 0.0f),
                                  Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const Mathematics::Matrix4x4 proj = Mathematics::MakePerspectiveLH_ZO_ReverseZ(
        60.0f * 3.14159265f / 180.0f, 1.0f, 0.1f, 500.0f);
    const Mathematics::Matrix4x4 viewProj = proj * view;

    const auto runOnce = [&](bool useCompressed, std::vector<float>& outDepth, std::vector<uint16>& outNormUv)
    {
        ClusterLODCullViewGPU viewGpu{};
        std::memcpy(viewGpu.viewProj, viewProj.Data(), sizeof(viewGpu.viewProj));
        ClusterLODSoftwareRasterizer::ExtractReverseZFrustumPlanes(viewProj, viewGpu.frustumPlanes);
        viewGpu.cameraPosAndNear[0] = 0.0f;
        viewGpu.cameraPosAndNear[1] = 18.0f;
        viewGpu.cameraPosAndNear[2] = 28.0f;
        viewGpu.cameraPosAndNear[3] = 0.1f;
        viewGpu.viewportAndError[0] = static_cast<float>(kW);
        viewGpu.viewportAndError[1] = static_cast<float>(kH);
        viewGpu.viewportAndError[2] = 100.0f;
        viewGpu.viewportAndError[3] = std::abs(proj[1][1]) * 0.5f * static_cast<float>(kH);
        viewGpu.candidateAndHzb[0] = static_cast<uint32>(hier.Clusters.size());
        viewGpu.extraParams[0] = 512.0f; // push all clusters into SW path for direct parity comparison
        const uint32 viewFlags = useCompressed ? kClusterLODViewFlagCompressed : 0u;
        std::memcpy(&viewGpu.extraParams[2], &viewFlags, sizeof(uint32));

        ClusterLODInstanceGPU inst{};
        inst.boundsScaleFlags[1] = 1.0f; // two-sided
        std::vector<ClusterLODVisibleClusterGPU> candidates;
        candidates.reserve(hier.Clusters.size());
        for (uint32 i = 0u; i < static_cast<uint32>(hier.Clusters.size()); ++i)
            candidates.push_back({0u, i, 0u, 0u});

        const uint32 cap = std::max<uint32>(static_cast<uint32>(candidates.size()) * 2u, 64u);
        const std::vector<ClusterLODVisibleClusterGPU> zeroVis(cap);
        const std::vector<uint32> zeroReqs(std::max(hier.PageCount, 4u), 0u);
        const std::vector<uint32> zeroVisData(static_cast<size_t>(kW) * kH * 2u, 0u);
        ClusterLODCullStateGPU initState{};
        initState.visibleCapacity = cap;

        auto mkTex = [&](TextureFormat fmt) -> TextureHandle
        {
            TextureDesc td{};
            td.width = kW; td.height = kH; td.mipLevels = 1; td.arrayLayers = 1;
            td.format = static_cast<uint32>(fmt);
            td.usage = static_cast<uint32>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource |
                                           TextureUsage::TransferSrc);
            const TextureHandle t = m_Device->CreateTexture(td);
            m_Textures.push_back(t);
            return t;
        };
        const TextureHandle depthOut = mkTex(TextureFormat::R32_FLOAT);
        const TextureHandle normUvOut = mkTex(TextureFormat::R16G16B16A16_FLOAT);

        const BufferHandle viewBuf = MakeBuffer(&viewGpu, sizeof(viewGpu), BufferUsage::Uniform, BufferMemoryUsage::Upload);
        const BufferHandle instBuf = MakeBuffer(&inst, sizeof(inst), BufferUsage::Storage, BufferMemoryUsage::Upload);
        const BufferHandle clusBuf = MakeBuffer(hier.Clusters.data(), hier.Clusters.size() * sizeof(ClusterLODClusterGPU),
                                                BufferUsage::Storage, BufferMemoryUsage::Upload);
        const BufferHandle candBuf = MakeBuffer(candidates.data(), candidates.size() * sizeof(ClusterLODVisibleClusterGPU),
                                                BufferUsage::Storage, BufferMemoryUsage::Upload);
        const BufferHandle vertBuf = MakeBuffer(hier.Vertices.data(), hier.Vertices.size() * sizeof(ClusterLODVertexGPU),
                                                BufferUsage::Storage, BufferMemoryUsage::Upload);
        const BufferHandle idxBuf = MakeBuffer(hier.Indices.data(), hier.Indices.size() * sizeof(uint32),
                                               BufferUsage::Storage, BufferMemoryUsage::Upload);
        const BufferHandle compDescBuf = MakeBuffer(
            hier.Compressed.Descriptors.data(),
            hier.Compressed.Descriptors.size() * sizeof(CompressedMeshletDescriptor),
            BufferUsage::Storage, BufferMemoryUsage::Upload);
        const BufferHandle compWordsBuf = MakeBuffer(
            hier.Compressed.WordStream.data(),
            hier.Compressed.WordStream.size() * sizeof(uint32),
            BufferUsage::Storage, BufferMemoryUsage::Upload);
        const BufferHandle stateBuf = MakeBuffer(&initState, sizeof(initState), BufferUsage::Storage, BufferMemoryUsage::Upload);
        const BufferHandle visListBuf = MakeBuffer(zeroVis.data(), cap * sizeof(ClusterLODVisibleClusterGPU),
                                                   BufferUsage::Storage, BufferMemoryUsage::Upload);
        const BufferHandle retryBuf = MakeBuffer(zeroVis.data(), cap * sizeof(ClusterLODVisibleClusterGPU),
                                                 BufferUsage::Storage, BufferMemoryUsage::Upload);
        const BufferHandle reqBuf = MakeBuffer(zeroReqs.data(), zeroReqs.size() * sizeof(uint32),
                                               BufferUsage::Storage, BufferMemoryUsage::Upload);
        const BufferHandle visDataBuf = MakeBuffer(zeroVisData.data(), zeroVisData.size() * sizeof(uint32),
                                                   BufferUsage::Storage, BufferMemoryUsage::Upload);
        const BufferHandle depthRb = m_Device->CreateReadbackBuffer(static_cast<uint64>(kW) * kH * sizeof(float));
        const BufferHandle normUvRb = m_Device->CreateReadbackBuffer(static_cast<uint64>(kW) * kH * 4u * sizeof(uint16));
        m_Buffers.push_back(depthRb);
        m_Buffers.push_back(normUvRb);

        ClusterLODSoftwareRasterInputs rin{};
        rin.ViewBuffer = viewBuf;
        rin.InstancesBuffer = instBuf;
        rin.InstancesSize = sizeof(inst);
        rin.ClustersBuffer = clusBuf;
        rin.ClustersSize = hier.Clusters.size() * sizeof(ClusterLODClusterGPU);
        rin.CandidatesBuffer = candBuf;
        rin.CandidatesSize = candidates.size() * sizeof(ClusterLODVisibleClusterGPU);
        rin.VerticesBuffer = vertBuf;
        rin.VerticesSize = hier.Vertices.size() * sizeof(ClusterLODVertexGPU);
        rin.IndicesBuffer = idxBuf;
        rin.IndicesSize = hier.Indices.size() * sizeof(uint32);
        if (useCompressed)
        {
            rin.CompressedDescBuffer = compDescBuf;
            rin.CompressedDescSize = hier.Compressed.Descriptors.size() * sizeof(CompressedMeshletDescriptor);
            rin.CompressedWordsBuffer = compWordsBuf;
            rin.CompressedWordsSize = hier.Compressed.WordStream.size() * sizeof(uint32);
        }
        rin.StateBuffer = stateBuf;
        rin.VisibleBuffer = visListBuf;
        rin.VisibleSize = cap * sizeof(ClusterLODVisibleClusterGPU);
        rin.RetryBuffer = retryBuf;
        rin.RetrySize = rin.VisibleSize;
        rin.PageRequestsBuffer = reqBuf;
        rin.PageRequestsSize = zeroReqs.size() * sizeof(uint32);
        rin.VisBuffer = visDataBuf;
        rin.VisBufferSize = zeroVisData.size() * sizeof(uint32);
        rin.HzbTexture = MakeZeroHzb();
        rin.HzbSampler = m_PointSampler;
        rin.OutDepthTexture = depthOut;
        rin.OutNormalUvTexture = normUvOut;
        rin.CandidateCount = static_cast<uint32>(candidates.size());
        rin.MaxSwWorkgroups = static_cast<uint32>(candidates.size());
        rin.Width = kW;
        rin.Height = kH;

        auto cl = m_Device->CreateCommandList(IDevice::QueueType::Graphics);
        cl->Begin();
        cl->Barrier(ResourceBarrier::CreateTextureBarrier(depthOut, ResourceState::Undefined, ResourceState::UnorderedAccess));
        cl->Barrier(ResourceBarrier::CreateTextureBarrier(normUvOut, ResourceState::Undefined, ResourceState::UnorderedAccess));
        m_Rasterizer.RecordCull(*cl, rin);
        cl->Barrier(ResourceBarrier::CreateBufferBarrier(stateBuf, ResourceState::UnorderedAccess, ResourceState::ShaderResource));
        cl->Barrier(ResourceBarrier::CreateBufferBarrier(visListBuf, ResourceState::UnorderedAccess, ResourceState::ShaderResource));
        m_Rasterizer.RecordSoftwareRasterPass(*cl, rin, 0u);
        cl->Barrier(ResourceBarrier::CreateBufferBarrier(visDataBuf, ResourceState::UnorderedAccess, ResourceState::UnorderedAccess));
        m_Rasterizer.RecordSoftwareRasterPass(*cl, rin, 1u);
        cl->Barrier(ResourceBarrier::CreateBufferBarrier(visDataBuf, ResourceState::UnorderedAccess, ResourceState::ShaderResource));
        m_Rasterizer.RecordResolve(*cl, rin);
        cl->Barrier(ResourceBarrier::CreateTextureBarrier(depthOut, ResourceState::UnorderedAccess, ResourceState::CopySource));
        cl->Barrier(ResourceBarrier::CreateTextureBarrier(normUvOut, ResourceState::UnorderedAccess, ResourceState::CopySource));
        cl->CopyTextureSubresourceToBuffer(depthOut, 0u, 0u, depthRb, kW, kH);
        cl->CopyTextureSubresourceToBuffer(normUvOut, 0u, 0u, normUvRb, kW, kH);
        cl->End();
        m_Device->ExecuteCommandLists({cl.get()});
        m_Device->WaitForIdle();

        const auto* dPtr = static_cast<const float*>(m_Device->MapBuffer(depthRb));
        const auto* nPtr = static_cast<const uint16*>(m_Device->MapBuffer(normUvRb));
        ASSERT_NE(dPtr, nullptr);
        ASSERT_NE(nPtr, nullptr);
        outDepth.assign(dPtr, dPtr + kW * kH);
        outNormUv.assign(nPtr, nPtr + kW * kH * 4u);
        m_Device->UnmapBuffer(normUvRb);
        m_Device->UnmapBuffer(depthRb);
    };

    std::vector<float> rawDepth, cmpDepth;
    std::vector<uint16> rawNormUv, cmpNormUv;
    ASSERT_NO_FATAL_FAILURE(runOnce(false, rawDepth, rawNormUv));
    ASSERT_NO_FATAL_FAILURE(runOnce(true, cmpDepth, cmpNormUv));

    uint32 coveredRaw = 0u;
    uint32 coveredCmp = 0u;
    uint32 matchedDepth = 0u;
    double maxNormErr = 0.0;
    double maxUvErr = 0.0;
    for (size_t i = 0u; i < rawDepth.size(); ++i)
    {
        const bool rHit = rawDepth[i] > 0.0f;
        const bool cHit = cmpDepth[i] > 0.0f;
        if (rHit) ++coveredRaw;
        if (cHit) ++coveredCmp;
        if (rHit && cHit)
        {
            EXPECT_NEAR(cmpDepth[i], rawDepth[i], 2.0e-3f) << "pixel " << i;
            ++matchedDepth;
            const double rnX = glm::unpackHalf1x16(rawNormUv[i * 4u + 0u]);
            const double rnY = glm::unpackHalf1x16(rawNormUv[i * 4u + 1u]);
            const double cnX = glm::unpackHalf1x16(cmpNormUv[i * 4u + 0u]);
            const double cnY = glm::unpackHalf1x16(cmpNormUv[i * 4u + 1u]);
            maxNormErr = std::max({maxNormErr, std::abs(cnX - rnX), std::abs(cnY - rnY)});
            const double rU = glm::unpackHalf1x16(rawNormUv[i * 4u + 2u]);
            const double rV = glm::unpackHalf1x16(rawNormUv[i * 4u + 3u]);
            const double cU = glm::unpackHalf1x16(cmpNormUv[i * 4u + 2u]);
            const double cV = glm::unpackHalf1x16(cmpNormUv[i * 4u + 3u]);
            maxUvErr = std::max({maxUvErr, std::abs(cU - rU), std::abs(cV - rV)});
        }
    }
    EXPECT_GT(coveredRaw, 100u);
    EXPECT_GT(coveredCmp, 100u);
    EXPECT_GT(matchedDepth * 100u, coveredRaw * 95u) << "coveredRaw=" << coveredRaw << " coveredCmp=" << coveredCmp;
    EXPECT_LT(maxNormErr, 0.08);
    EXPECT_LT(maxUvErr, 0.05);
}

TEST_F(ClusterLODSoftwareRasterTest, GpuSkinningDeformsClusterVerticesAndRefitsBoundsBeforeSoftwareRaster)
{
    constexpr uint32 kW = 64u;
    constexpr uint32 kH = 64u;
    const Mathematics::Matrix4x4 proj = Mathematics::MakePerspectiveLH_ZO_ReverseZ(1.04719755f, 1.0f, 0.1f, 500.0f);
    const Mathematics::Matrix4x4 view = Mathematics::MakeLookAtLH(
        Mathematics::Vector3(0.0f, 0.0f, 0.0f),
        Mathematics::Vector3(0.0f, 0.0f, 1.0f),
        Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const Mathematics::Matrix4x4 viewProj = proj * view;

    ClusterLODCullViewGPU viewGpu{};
    std::memcpy(viewGpu.viewProj, &viewProj[0][0], sizeof(viewGpu.viewProj));
    ClusterLODSoftwareRasterizer::ExtractReverseZFrustumPlanes(viewProj, viewGpu.frustumPlanes);
    viewGpu.cameraPosAndNear[3] = 0.1f;
    viewGpu.viewportAndError[0] = static_cast<float>(kW);
    viewGpu.viewportAndError[1] = static_cast<float>(kH);
    viewGpu.viewportAndError[2] = 10.0f;
    viewGpu.viewportAndError[3] = proj[1][1] * static_cast<float>(kH) * 0.5f;
    viewGpu.candidateAndHzb[0] = 1u;
    viewGpu.extraParams[0] = kClusterLODSoftwareMaxDiameterPx;

    ClusterLODInstanceGPU inst{};
    inst.boundsScaleFlags[1] = static_cast<float>(kClusterLODInstFlagTwoSided | kClusterLODInstFlagSkinned);

    // Rest triangle centered at x=0, z=12. Bone 1 translates +3.5 along X.
    ClusterLODClusterGPU restCluster{};
    restCluster.boundSphere[0] = 0.0f; restCluster.boundSphere[1] = 0.0f;
    restCluster.boundSphere[2] = 12.0f; restCluster.boundSphere[3] = 2.0f;
    restCluster.geomRange[0] = 0u; restCluster.geomRange[1] = 3u;
    restCluster.geomRange[2] = 0u; restCluster.geomRange[3] = 1u;
    restCluster.lodErrorAndFlags[0] = 0.0f; restCluster.lodErrorAndFlags[1] = 1.0e6f;

    const std::vector<ClusterLODVertexGPU> restVerts = {
        {{-1.0f, -1.0f, 12.0f, 0.5f}, {0.0f, 0.0f, -1.0f, 0.5f}},
        {{ 1.0f, -1.0f, 12.0f, 0.5f}, {0.0f, 0.0f, -1.0f, 0.5f}},
        {{ 0.0f,  1.0f, 12.0f, 0.5f}, {0.0f, 0.0f, -1.0f, 0.5f}},
    };
    const std::vector<ClusterLODVertexSkinGPU> skins = {
        {{0u, 0u, 0u, 0u}, {1.0f, 0.0f, 0.0f, 0.0f}, {0u, 0u, 0u, 0u}, {0.0f, 0.0f, 0.0f, 0.0f}},
        {{0u, 0u, 0u, 0u}, {1.0f, 0.0f, 0.0f, 0.0f}, {0u, 0u, 0u, 0u}, {0.0f, 0.0f, 0.0f, 0.0f}},
        {{0u, 0u, 0u, 0u}, {1.0f, 0.0f, 0.0f, 0.0f}, {0u, 0u, 0u, 0u}, {0.0f, 0.0f, 0.0f, 0.0f}},
    };
    // Bone 0 = identity (reserved bind-pose slot), Bone 1 = translate +3.5 on X.
    const std::vector<float> palette = {
        1.0f, 0.0f, 0.0f, 0.0f,  0.0f, 1.0f, 0.0f, 0.0f,  0.0f, 0.0f, 1.0f, 0.0f,
        1.0f, 0.0f, 0.0f, 3.5f,  0.0f, 1.0f, 0.0f, 0.0f,  0.0f, 0.0f, 1.0f, 0.0f,
    };
    ClusterLODSkinDispatchGPU dispatch{};
    dispatch.srcVertexOffset = 0u;
    dispatch.dstVertexOffset = 0u;
    dispatch.vertexCount = 3u;
    dispatch.atlasBoneOffset = 1u;
    dispatch.srcClusterOffset = 0u;
    dispatch.dstClusterOffset = 0u;
    dispatch.clusterCount = 1u;
    dispatch.srcNodeOffset = 0u;
    dispatch.dstNodeOffset = 0u;
    dispatch.nodeCount = 1u;
    dispatch.flags = kClusterLODDeformFlagSkinned;
    const std::vector<ClusterLODMorphHeaderGPU> morphHeaders(3u);
    const std::vector<ClusterLODMorphDeltaGPU> morphDeltas(1u);
    const std::vector<float> morphWeights(1u, 0.0f);
    ClusterLODNodeGPU restNode{};
    restNode.childAndPage[2] = 0u;
    restNode.childAndPage[3] = 1u | kClusterLODNodeFlagLeaf;
    const std::vector<uint32> indices = {0u, 1u, 2u};
    const std::vector<ClusterLODVisibleClusterGPU> candidates = {{0u, 0u, 0u, 0u}};
    ClusterLODCullStateGPU initState{};
    initState.visibleCapacity = 4u;
    const std::vector<ClusterLODVisibleClusterGPU> zeroVis(4u);
    const std::vector<uint32> zeroVisData(static_cast<size_t>(kW) * kH * 2u, 0u);
    const std::vector<uint32> zeroReqs(4u, 0u);

    auto mkTex = [&](TextureFormat fmt) -> TextureHandle
    {
        TextureDesc td{};
        td.width = kW; td.height = kH; td.mipLevels = 1; td.arrayLayers = 1;
        td.format = static_cast<uint32>(fmt);
        td.usage = static_cast<uint32>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource |
                                       TextureUsage::TransferSrc);
        const TextureHandle t = m_Device->CreateTexture(td);
        m_Textures.push_back(t);
        return t;
    };
    const TextureHandle depthOut = mkTex(TextureFormat::R32_FLOAT);
    const TextureHandle normUvOut = mkTex(TextureFormat::R16G16B16A16_FLOAT);

    const BufferHandle viewBuf = MakeBuffer(&viewGpu, sizeof(viewGpu), BufferUsage::Uniform, BufferMemoryUsage::Upload);
    const BufferHandle instBuf = MakeBuffer(&inst, sizeof(inst), BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle restVertBuf = MakeBuffer(restVerts.data(), restVerts.size() * sizeof(ClusterLODVertexGPU),
                                                BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle deformedVertBuf = MakeBuffer(restVerts.data(), restVerts.size() * sizeof(ClusterLODVertexGPU),
                                                    BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle skinBuf = MakeBuffer(skins.data(), skins.size() * sizeof(ClusterLODVertexSkinGPU),
                                            BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle paletteBuf = MakeBuffer(palette.data(), palette.size() * sizeof(float),
                                               BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle dispatchBuf = MakeBuffer(&dispatch, sizeof(dispatch), BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle staticClusBuf = MakeBuffer(&restCluster, sizeof(restCluster), BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle clusBuf = MakeBuffer(&restCluster, sizeof(restCluster), BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle staticNodeBuf = MakeBuffer(&restNode, sizeof(restNode), BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle deformedNodeBuf = MakeBuffer(&restNode, sizeof(restNode), BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle morphHdrBuf = MakeBuffer(morphHeaders.data(), morphHeaders.size() * sizeof(ClusterLODMorphHeaderGPU),
                                                BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle morphDeltaBuf = MakeBuffer(morphDeltas.data(), morphDeltas.size() * sizeof(ClusterLODMorphDeltaGPU),
                                                  BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle morphWeightBuf = MakeBuffer(morphWeights.data(), morphWeights.size() * sizeof(float),
                                                   BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle candBuf = MakeBuffer(candidates.data(), sizeof(ClusterLODVisibleClusterGPU),
                                            BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle idxBuf = MakeBuffer(indices.data(), indices.size() * sizeof(uint32),
                                           BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle stateBuf = MakeBuffer(&initState, sizeof(initState), BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle visListBuf = MakeBuffer(zeroVis.data(), zeroVis.size() * sizeof(ClusterLODVisibleClusterGPU),
                                               BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle retryBuf = MakeBuffer(zeroVis.data(), zeroVis.size() * sizeof(ClusterLODVisibleClusterGPU),
                                             BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle reqBuf = MakeBuffer(zeroReqs.data(), zeroReqs.size() * sizeof(uint32),
                                           BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle visDataBuf = MakeBuffer(zeroVisData.data(), zeroVisData.size() * sizeof(uint32),
                                               BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle clusRb = m_Device->CreateReadbackBuffer(sizeof(ClusterLODClusterGPU));
    const BufferHandle depthRb = m_Device->CreateReadbackBuffer(static_cast<uint64>(kW) * kH * sizeof(float));
    m_Buffers.push_back(clusRb);
    m_Buffers.push_back(depthRb);

    ClusterLODSkinInputs sin{};
    sin.RestVerticesBuffer = restVertBuf;
    sin.RestVerticesSize = restVerts.size() * sizeof(ClusterLODVertexGPU);
    sin.VertexSkinsBuffer = skinBuf;
    sin.VertexSkinsSize = skins.size() * sizeof(ClusterLODVertexSkinGPU);
    sin.BonePaletteAtlasBuffer = paletteBuf;
    sin.BonePaletteAtlasSize = palette.size() * sizeof(float);
    sin.SkinDispatchesBuffer = dispatchBuf;
    sin.SkinDispatchesSize = sizeof(dispatch);
    sin.DeformedVerticesBuffer = deformedVertBuf;
    sin.DeformedVerticesSize = sin.RestVerticesSize;
    sin.ClustersBuffer = clusBuf;
    sin.ClustersSize = sizeof(restCluster);
    sin.MorphHeadersBuffer = morphHdrBuf;
    sin.MorphHeadersSize = morphHeaders.size() * sizeof(ClusterLODMorphHeaderGPU);
    sin.MorphDeltasBuffer = morphDeltaBuf;
    sin.MorphDeltasSize = morphDeltas.size() * sizeof(ClusterLODMorphDeltaGPU);
    sin.MorphWeightsBuffer = morphWeightBuf;
    sin.MorphWeightsSize = morphWeights.size() * sizeof(float);
    sin.StaticClustersBuffer = staticClusBuf;
    sin.StaticClustersSize = sizeof(restCluster);
    sin.StaticNodesBuffer = staticNodeBuf;
    sin.StaticNodesSize = sizeof(restNode);
    sin.DeformedNodesBuffer = deformedNodeBuf;
    sin.DeformedNodesSize = sizeof(restNode);

    ClusterLODSoftwareRasterInputs rin{};
    rin.ViewBuffer = viewBuf;
    rin.InstancesBuffer = instBuf;
    rin.InstancesSize = sizeof(inst);
    rin.ClustersBuffer = clusBuf;
    rin.ClustersSize = sizeof(restCluster);
    rin.CandidatesBuffer = candBuf;
    rin.CandidatesSize = sizeof(ClusterLODVisibleClusterGPU);
    rin.VerticesBuffer = deformedVertBuf;
    rin.VerticesSize = sin.DeformedVerticesSize;
    rin.IndicesBuffer = idxBuf;
    rin.IndicesSize = indices.size() * sizeof(uint32);
    rin.StateBuffer = stateBuf;
    rin.VisibleBuffer = visListBuf;
    rin.VisibleSize = zeroVis.size() * sizeof(ClusterLODVisibleClusterGPU);
    rin.RetryBuffer = retryBuf;
    rin.RetrySize = rin.VisibleSize;
    rin.PageRequestsBuffer = reqBuf;
    rin.PageRequestsSize = zeroReqs.size() * sizeof(uint32);
    rin.VisBuffer = visDataBuf;
    rin.VisBufferSize = zeroVisData.size() * sizeof(uint32);
    rin.HzbTexture = MakeZeroHzb();
    rin.HzbSampler = m_PointSampler;
    rin.OutDepthTexture = depthOut;
    rin.OutNormalUvTexture = normUvOut;
    rin.CandidateCount = 1u;
    rin.MaxSwWorkgroups = 1u;
    rin.Width = kW;
    rin.Height = kH;

    auto cl = m_Device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    cl->Barrier(ResourceBarrier::CreateTextureBarrier(depthOut, ResourceState::Undefined, ResourceState::UnorderedAccess));
    cl->Barrier(ResourceBarrier::CreateTextureBarrier(normUvOut, ResourceState::Undefined, ResourceState::UnorderedAccess));
    m_Rasterizer.RecordPrepareDeformedSlices(*cl, sin, 0u, 1u);
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(clusBuf, ResourceState::UnorderedAccess, ResourceState::UnorderedAccess));
    m_Rasterizer.RecordSkinVertices(*cl, sin, 0u, 3u);
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(deformedVertBuf, ResourceState::UnorderedAccess, ResourceState::UnorderedAccess));
    m_Rasterizer.RecordRefitSkinnedClusterBounds(*cl, sin, 0u, 1u);
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(clusBuf, ResourceState::UnorderedAccess, ResourceState::ShaderResource));
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(deformedVertBuf, ResourceState::UnorderedAccess, ResourceState::ShaderResource));
    m_Rasterizer.RecordCull(*cl, rin);
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(stateBuf, ResourceState::UnorderedAccess, ResourceState::ShaderResource));
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(visListBuf, ResourceState::UnorderedAccess, ResourceState::ShaderResource));
    m_Rasterizer.RecordSoftwareRasterPass(*cl, rin, 0u);
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(visDataBuf, ResourceState::UnorderedAccess, ResourceState::UnorderedAccess));
    m_Rasterizer.RecordSoftwareRasterPass(*cl, rin, 1u);
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(visDataBuf, ResourceState::UnorderedAccess, ResourceState::ShaderResource));
    m_Rasterizer.RecordResolve(*cl, rin);
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(clusBuf, ResourceState::ShaderResource, ResourceState::CopySource));
    cl->Barrier(ResourceBarrier::CreateTextureBarrier(depthOut, ResourceState::UnorderedAccess, ResourceState::CopySource));
    cl->CopyBuffer(clusBuf, clusRb, sizeof(ClusterLODClusterGPU));
    cl->CopyTextureSubresourceToBuffer(depthOut, 0u, 0u, depthRb, kW, kH);
    cl->End();
    m_Device->ExecuteCommandLists({cl.get()});
    m_Device->WaitForIdle();

    const auto* refit = static_cast<const ClusterLODClusterGPU*>(m_Device->MapBuffer(clusRb));
    const auto* depths = static_cast<const float*>(m_Device->MapBuffer(depthRb));
    ASSERT_NE(refit, nullptr);
    ASSERT_NE(depths, nullptr);
    EXPECT_NEAR(refit->boundSphere[0], 3.5f, 1.0e-3f);
    EXPECT_NEAR(refit->boundSphere[2], 12.0f, 1.0e-3f);

    // Rest center (32, 32) should now be empty; skinned triangle center shifted right along +X.
    EXPECT_FLOAT_EQ(depths[32u * kW + 32u], 0.0f);
    uint32 rightHits = 0u;
    for (uint32 y = 0u; y < kH; ++y)
        for (uint32 x = kW / 2u + 4u; x < kW; ++x)
            if (depths[y * kW + x] > 0.0f)
                ++rightHits;
    EXPECT_GT(rightHits, 10u);

    m_Device->UnmapBuffer(depthRb);
    m_Device->UnmapBuffer(clusRb);
}

TEST_F(ClusterLODSoftwareRasterTest, VisShadeWithClusteredLightsAndSpecularIblProducesBrighterLitOutput)
{
    constexpr uint32 kW = 16u;
    constexpr uint32 kH = 16u;
    ClusterLODVisMaterialShadeFeature shadeFeature;

    RenderGraph::RGResourcePool persistent(m_Device.get());
    RenderGraph::RGTransientPool transient(m_Device.get());
    RenderGraph::RGUploadRing ring(m_Device.get(), 2u, 1024u * 1024u);

    const Mathematics::Matrix4x4 proj = Mathematics::MakePerspectiveLH_ZO_ReverseZ(1.04719755f, 1.0f, 0.1f, 100.0f);
    const Mathematics::Matrix4x4 view = Mathematics::MakeLookAtLH(
        Mathematics::Vector3(0.0f, 0.0f, 0.0f),
        Mathematics::Vector3(0.0f, 0.0f, 1.0f),
        Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const Mathematics::Matrix4x4 viewProj = proj * view;

    ClusterLODCullViewGPU viewGpu{};
    std::memcpy(viewGpu.viewProj, &viewProj[0][0], sizeof(viewGpu.viewProj));
    viewGpu.cameraPosAndNear[3] = 0.1f;
    viewGpu.viewportAndError[0] = static_cast<float>(kW);
    viewGpu.viewportAndError[1] = static_cast<float>(kH);
    viewGpu.viewportAndError[2] = 10.0f;
    viewGpu.viewportAndError[3] = proj[1][1] * static_cast<float>(kH) * 0.5f;

    ClusterLODInstanceGPU inst{};
    ClusterLODClusterGPU cluster{};
    cluster.boundSphere[2] = 10.0f; cluster.boundSphere[3] = 5.0f;
    cluster.geomRange[0] = 0u; cluster.geomRange[1] = 3u;
    cluster.geomRange[2] = 0u; cluster.geomRange[3] = 1u;
    const std::vector<ClusterLODVertexGPU> verts = {
        {{-4.0f, -4.0f, 10.0f, 0.5f}, {0.0f, 0.0f, -1.0f, 0.5f}},
        {{ 4.0f, -4.0f, 10.0f, 0.5f}, {0.0f, 0.0f, -1.0f, 0.5f}},
        {{ 0.0f,  4.0f, 10.0f, 0.5f}, {0.0f, 0.0f, -1.0f, 0.5f}},
    };
    const std::vector<uint32> indices = {0u, 1u, 2u};
    const ClusterLODVisibleClusterGPU visEntry{0u, 0u, 0u, 0u};
    ClusterLODVisMaterialGPU mat{};
    mat.BaseColorAndAlpha = Mathematics::Vector4{0.8f, 0.8f, 0.8f, 1.0f};
    mat.EmissiveAndRoughness = Mathematics::Vector4{0.0f, 0.0f, 0.0f, 0.25f};
    mat.MetallicAoAndFlags = Mathematics::Vector4{0.0f, 1.0f, 0.5f, 0.0f};
    const float depthVal = (proj[2].z * 10.0f + proj[3].z) / 10.0f;
    std::vector<uint32> visData(kW * kH * 2u, 0u);
    for (uint32 i = 0u; i < kW * kH; ++i)
    {
        visData[i * 2u + 0u] = FloatBits(depthVal);
        visData[i * 2u + 1u] = (1u << 7u); // visible cluster 0, tri 0
    }

    auto runShade = [&](bool withIblSpec) -> float
    {
        RenderGraph::RGFrame frame(m_Device.get(), &persistent, &transient, &ring);
        frame.BeginFrame(withIblSpec ? 2ull : 1ull);

        auto uploadBuf = [&](const char* name, const void* data, uint64 bytes, BufferUsage usage)
        {
            BufferDesc bd{};
            bd.size = bytes;
            bd.usage = static_cast<uint32>(usage | BufferUsage::TransferDst);
            bd.memoryUsage = BufferMemoryUsage::DeviceLocal;
            bd.debugName = name;
            const auto buf = frame.CreateBuffer(name, bd);
            const auto up = frame.AllocUpload(bytes, 16u);
            std::memcpy(up.Ptr, data, bytes);
            frame.AddPass(name, PassPhase::kEarlySetup,
                          [buf](RenderGraph::RGPassBuilder& b) { b.Write(buf, RenderGraph::RGBufferWrite::CopyDst); },
                          [buf, up, bytes](RenderGraph::RGContext& ctx) {
                              if (ctx.Cmd) ctx.Cmd->CopyBuffer(up.Buffer, ctx.GetBuffer(buf), bytes, up.Offset, 0u);
                          });
            return buf;
        };

        auto makeCube = [&](const char* name, uint16 halfVal)
        {
            TextureDesc cd{};
            cd.width = 1u; cd.height = 1u; cd.depth = 1u; cd.mipLevels = 1u; cd.arrayLayers = 6u; cd.sampleCount = 1u;
            cd.format = static_cast<uint32>(TextureFormat::R16G16B16A16_FLOAT);
            cd.usage = static_cast<uint32>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
            cd.flags = TextureCreateFlags::CubeCompatible;
            cd.debugName = name;
            const auto tex = frame.CreateTexture(name, cd);
            const std::array<uint16, 24> px = {
                halfVal, halfVal, halfVal, glm::packHalf1x16(1.0f),
                halfVal, halfVal, halfVal, glm::packHalf1x16(1.0f),
                halfVal, halfVal, halfVal, glm::packHalf1x16(1.0f),
                halfVal, halfVal, halfVal, glm::packHalf1x16(1.0f),
                halfVal, halfVal, halfVal, glm::packHalf1x16(1.0f),
                halfVal, halfVal, halfVal, glm::packHalf1x16(1.0f),
            };
            const auto up = frame.AllocUpload(sizeof(px), 16u);
            std::memcpy(up.Ptr, px.data(), sizeof(px));
            frame.AddPass(name, PassPhase::kEarlySetup,
                          [tex](RenderGraph::RGPassBuilder& b) { b.Write(tex, RenderGraph::RGTextureWrite::CopyDst); },
                          [tex, up](RenderGraph::RGContext& ctx) {
                              if (!ctx.Cmd) return;
                              const TextureHandle t = ctx.GetTexture(tex);
                              for (uint32 f = 0u; f < 6u; ++f)
                                  ctx.Cmd->CopyBufferToTextureSubresource(up.Buffer, t, 0u, f, 1u, 1u, up.Offset + f * 8u);
                          });
            return tex;
        };

        auto makeLut = [&]()
        {
            TextureDesc ld{};
            ld.width = 1u; ld.height = 1u; ld.depth = 1u; ld.mipLevels = 1u; ld.arrayLayers = 1u; ld.sampleCount = 1u;
            ld.format = static_cast<uint32>(TextureFormat::R16G16B16A16_FLOAT);
            ld.usage = static_cast<uint32>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
            ld.debugName = "Test.BrdfLut";
            const auto tex = frame.CreateTexture("Test.BrdfLut", ld);
            const std::array<uint16, 4> px = {glm::packHalf1x16(1.0f), glm::packHalf1x16(0.1f), 0u, 0u};
            const auto up = frame.AllocUpload(sizeof(px), 16u);
            std::memcpy(up.Ptr, px.data(), sizeof(px));
            frame.AddPass("Test.BrdfLut", PassPhase::kEarlySetup,
                          [tex](RenderGraph::RGPassBuilder& b) { b.Write(tex, RenderGraph::RGTextureWrite::CopyDst); },
                          [tex, up](RenderGraph::RGContext& ctx) {
                              if (ctx.Cmd)
                                  ctx.Cmd->CopyBufferToTextureSubresource(up.Buffer, ctx.GetTexture(tex), 0u, 0u, 1u, 1u, up.Offset);
                          });
            return tex;
        };

        ClusterLODVisShadeInputs sin{};
        sin.ViewBuffer = uploadBuf("Test.View", &viewGpu, sizeof(viewGpu), BufferUsage::Uniform);
        sin.ViewBufferBytes = sizeof(viewGpu);
        sin.InstancesBuffer = uploadBuf("Test.Inst", &inst, sizeof(inst), BufferUsage::Storage);
        sin.InstancesBytes = sizeof(inst);
        sin.ClustersBuffer = uploadBuf("Test.Clus", &cluster, sizeof(cluster), BufferUsage::Storage);
        sin.ClustersBytes = sizeof(cluster);
        sin.VerticesBuffer = uploadBuf("Test.Vert", verts.data(), verts.size() * sizeof(ClusterLODVertexGPU), BufferUsage::Storage);
        sin.VerticesBytes = verts.size() * sizeof(ClusterLODVertexGPU);
        sin.IndicesBuffer = uploadBuf("Test.Idx", indices.data(), indices.size() * sizeof(uint32), BufferUsage::Storage);
        sin.IndicesBytes = indices.size() * sizeof(uint32);
        sin.VisibleBuffer = uploadBuf("Test.VisEntry", &visEntry, sizeof(visEntry), BufferUsage::Storage);
        sin.VisibleBytes = sizeof(visEntry);
        sin.VisBuffer = uploadBuf("Test.VisData", visData.data(), visData.size() * sizeof(uint32), BufferUsage::Storage);
        sin.VisBufferBytes = visData.size() * sizeof(uint32);
        sin.MaterialsBuffer = uploadBuf("Test.Mat", &mat, sizeof(mat), BufferUsage::Storage);
        sin.MaterialsBytes = sizeof(mat);
        sin.Width = kW;
        sin.Height = kH;
        sin.MaterialCount = 1u;
        sin.Params.SunDirectionAndIntensity = Mathematics::Vector4{0.0f, 0.0f, -1.0f, 0.0f};
        sin.Params.AmbientSkyAndGround = Mathematics::Vector4{0.05f, 0.05f, 0.05f, 1.0f};
        if (withIblSpec)
        {
            sin.IblIrradiance = makeCube("Test.IblIrr", glm::packHalf1x16(1.0f));
            sin.IblPrefilter = makeCube("Test.IblPref", glm::packHalf1x16(2.0f));
            sin.IblBrdfLut = makeLut();
            sin.HasIblIrradiance = true;
            sin.HasIblSpecular = true;
        }

        ClusterLODVisShadeSettings settings{};
        settings.UseVirtualShadowMask = false;
        const ClusterLODVisShadeOutputs out = shadeFeature.DeclarePasses(frame, *m_Device, sin, settings);
        const BufferHandle rb = m_Device->CreateReadbackBuffer(static_cast<uint64>(kW) * kH * 4u * sizeof(uint16));
        m_Buffers.push_back(rb);
        frame.RequireTransferUsage(out.ShadedColor, TextureUsage::TransferSrc);
        frame.AddPass("Test.ReadShaded", PassPhase::kDefault,
                      [out](RenderGraph::RGPassBuilder& b) {
                          b.Read(out.ShadedColor, RenderGraph::RGTextureRead::CopySrc);
                          b.PreventCulling();
                      },
                      [out, rb, kW, kH](RenderGraph::RGContext& ctx) {
                          if (ctx.Cmd) ctx.Cmd->CopyTextureSubresourceToBuffer(ctx.GetTexture(out.ShadedColor), 0u, 0u, rb, kW, kH);
                      });
        frame.Execute();
        m_Device->WaitForIdle();

        const auto* px = static_cast<const uint16*>(m_Device->MapBuffer(rb));
        const size_t c = (kH / 2u) * kW + (kW / 2u);
        const float r = px ? glm::unpackHalf1x16(px[c * 4u + 0u]) : 0.0f;
        m_Device->UnmapBuffer(rb);
        return r;
    };

    const float ambientOnly = runShade(false);
    const float iblLit = runShade(true);
    EXPECT_GT(iblLit, ambientOnly + 0.1f) << "ambientOnly=" << ambientOnly << " iblLit=" << iblLit;
}

TEST_F(ClusterLODSoftwareRasterTest, GpuMorphAndEightBoneSkinningDeformsVerticesAndRefitsBounds)
{
    ClusterLODClusterGPU restCluster{};
    restCluster.boundSphere[2] = 10.0f;
    restCluster.boundSphere[3] = 2.0f;
    restCluster.geomRange[1] = 3u;
    restCluster.geomRange[3] = 1u;
    ClusterLODNodeGPU restNode{};
    restNode.childAndPage[2] = 0u;
    restNode.childAndPage[3] = 1u | kClusterLODNodeFlagLeaf;

    const std::vector<ClusterLODVertexGPU> restVerts = {
        {{-1.0f, 0.0f, 10.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f}},
        {{ 1.0f, 0.0f, 10.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f}},
        {{ 0.0f, 1.0f, 10.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f}},
    };
    const std::vector<ClusterLODVertexSkinGPU> skins = {
        {{0u, 0u, 0u, 0u}, {0.5f, 0.0f, 0.0f, 0.0f}, {5u, 0u, 0u, 0u}, {0.5f, 0.0f, 0.0f, 0.0f}},
        {{0u, 0u, 0u, 0u}, {0.5f, 0.0f, 0.0f, 0.0f}, {5u, 0u, 0u, 0u}, {0.5f, 0.0f, 0.0f, 0.0f}},
        {{0u, 0u, 0u, 0u}, {0.5f, 0.0f, 0.0f, 0.0f}, {5u, 0u, 0u, 0u}, {0.5f, 0.0f, 0.0f, 0.0f}},
    };
    // Slot 0 = reserved bind-pose identity; mesh bones 0..4 identity, bone 5 translates +2.0 along Y.
    std::vector<float> palette(7u * 12u, 0.0f);
    for (uint32 b = 0u; b < 7u; ++b)
    {
        palette[b * 12u + 0u] = 1.0f;
        palette[b * 12u + 5u] = 1.0f;
        palette[b * 12u + 10u] = 1.0f;
    }
    palette[6u * 12u + 7u] = 2.0f;

    const std::vector<ClusterLODMorphHeaderGPU> morphHeaders = {{0u, 1u}, {1u, 1u}, {2u, 1u}};
    std::vector<ClusterLODMorphDeltaGPU> morphDeltas(3u);
    for (auto& d : morphDeltas)
    {
        d.posDelta[0] = 3.0f;
        const uint32 targetIdx = 0u;
        std::memcpy(&d.normalDeltaAndTarget[3], &targetIdx, sizeof(uint32));
    }
    const std::vector<float> morphWeights = {0.5f}; // +1.5 X delta

    ClusterLODSkinDispatchGPU dispatch{};
    dispatch.vertexCount = 3u;
    dispatch.atlasBoneOffset = 1u;
    dispatch.clusterCount = 1u;
    dispatch.nodeCount = 1u;
    dispatch.morphWeightOffset = 0u;
    dispatch.morphTargetCount = 1u;
    dispatch.flags = kClusterLODDeformFlagSkinned | kClusterLODDeformFlagMorphed | kClusterLODDeformFlag8Bone;

    const BufferHandle restVertBuf = MakeBuffer(restVerts.data(), restVerts.size() * sizeof(ClusterLODVertexGPU),
                                                BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle deformedVertBuf = MakeBuffer(restVerts.data(), restVerts.size() * sizeof(ClusterLODVertexGPU),
                                                    BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle skinBuf = MakeBuffer(skins.data(), skins.size() * sizeof(ClusterLODVertexSkinGPU),
                                            BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle paletteBuf = MakeBuffer(palette.data(), palette.size() * sizeof(float),
                                               BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle dispatchBuf = MakeBuffer(&dispatch, sizeof(dispatch), BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle staticClusBuf = MakeBuffer(&restCluster, sizeof(restCluster), BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle deformedClusBuf = MakeBuffer(&restCluster, sizeof(restCluster), BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle staticNodeBuf = MakeBuffer(&restNode, sizeof(restNode), BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle deformedNodeBuf = MakeBuffer(&restNode, sizeof(restNode), BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle morphHdrBuf = MakeBuffer(morphHeaders.data(), morphHeaders.size() * sizeof(ClusterLODMorphHeaderGPU),
                                                BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle morphDeltaBuf = MakeBuffer(morphDeltas.data(), morphDeltas.size() * sizeof(ClusterLODMorphDeltaGPU),
                                                  BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle morphWeightBuf = MakeBuffer(morphWeights.data(), morphWeights.size() * sizeof(float),
                                                   BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle vertRb = m_Device->CreateReadbackBuffer(restVerts.size() * sizeof(ClusterLODVertexGPU));
    const BufferHandle clusRb = m_Device->CreateReadbackBuffer(sizeof(ClusterLODClusterGPU));
    m_Buffers.push_back(vertRb);
    m_Buffers.push_back(clusRb);

    ClusterLODSkinInputs sin{};
    sin.RestVerticesBuffer = restVertBuf;
    sin.RestVerticesSize = restVerts.size() * sizeof(ClusterLODVertexGPU);
    sin.VertexSkinsBuffer = skinBuf;
    sin.VertexSkinsSize = skins.size() * sizeof(ClusterLODVertexSkinGPU);
    sin.BonePaletteAtlasBuffer = paletteBuf;
    sin.BonePaletteAtlasSize = palette.size() * sizeof(float);
    sin.SkinDispatchesBuffer = dispatchBuf;
    sin.SkinDispatchesSize = sizeof(dispatch);
    sin.DeformedVerticesBuffer = deformedVertBuf;
    sin.DeformedVerticesSize = sin.RestVerticesSize;
    sin.ClustersBuffer = deformedClusBuf;
    sin.ClustersSize = sizeof(restCluster);
    sin.MorphHeadersBuffer = morphHdrBuf;
    sin.MorphHeadersSize = morphHeaders.size() * sizeof(ClusterLODMorphHeaderGPU);
    sin.MorphDeltasBuffer = morphDeltaBuf;
    sin.MorphDeltasSize = morphDeltas.size() * sizeof(ClusterLODMorphDeltaGPU);
    sin.MorphWeightsBuffer = morphWeightBuf;
    sin.MorphWeightsSize = morphWeights.size() * sizeof(float);
    sin.StaticClustersBuffer = staticClusBuf;
    sin.StaticClustersSize = sizeof(restCluster);
    sin.StaticNodesBuffer = staticNodeBuf;
    sin.StaticNodesSize = sizeof(restNode);
    sin.DeformedNodesBuffer = deformedNodeBuf;
    sin.DeformedNodesSize = sizeof(restNode);

    auto cl = m_Device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    m_Rasterizer.RecordPrepareDeformedSlices(*cl, sin, 0u, 1u);
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(deformedClusBuf, ResourceState::UnorderedAccess, ResourceState::UnorderedAccess));
    m_Rasterizer.RecordSkinVertices(*cl, sin, 0u, 3u);
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(deformedVertBuf, ResourceState::UnorderedAccess, ResourceState::UnorderedAccess));
    m_Rasterizer.RecordRefitSkinnedClusterBounds(*cl, sin, 0u, 1u);
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(deformedVertBuf, ResourceState::UnorderedAccess, ResourceState::CopySource));
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(deformedClusBuf, ResourceState::UnorderedAccess, ResourceState::CopySource));
    cl->CopyBuffer(deformedVertBuf, vertRb, sin.RestVerticesSize);
    cl->CopyBuffer(deformedClusBuf, clusRb, sizeof(ClusterLODClusterGPU));
    cl->End();
    m_Device->ExecuteCommandLists({cl.get()});
    m_Device->WaitForIdle();

    const auto* vertsOut = static_cast<const ClusterLODVertexGPU*>(m_Device->MapBuffer(vertRb));
    const auto* clusOut = static_cast<const ClusterLODClusterGPU*>(m_Device->MapBuffer(clusRb));
    ASSERT_NE(vertsOut, nullptr);
    ASSERT_NE(clusOut, nullptr);
    EXPECT_NEAR(vertsOut[0].posU[0], 0.5f, 1.0e-3f);  // -1.0 + 1.5 morph
    EXPECT_NEAR(vertsOut[0].posU[1], 1.0f, 1.0e-3f);  // 0.0 + 0.5 * 2.0 bone 5
    EXPECT_NEAR(clusOut->boundSphere[0], 1.5f, 1.0e-3f);
    EXPECT_NEAR(clusOut->boundSphere[1], 1.333f, 0.25f);
    m_Device->UnmapBuffer(clusRb);
    m_Device->UnmapBuffer(vertRb);
}

TEST_F(ClusterLODSoftwareRasterTest, VisShadeEvaluatesExtendedLayersAndWrcRestirOverrides)
{
    constexpr uint32 kW = 16u;
    constexpr uint32 kH = 16u;
    ClusterLODVisMaterialShadeFeature shadeFeature;

    RenderGraph::RGResourcePool persistent(m_Device.get());
    RenderGraph::RGTransientPool transient(m_Device.get());
    RenderGraph::RGUploadRing ring(m_Device.get(), 2u, 1024u * 1024u);

    const Mathematics::Matrix4x4 proj = Mathematics::MakePerspectiveLH_ZO_ReverseZ(1.04719755f, 1.0f, 0.1f, 100.0f);
    const Mathematics::Matrix4x4 view = Mathematics::MakeLookAtLH(
        Mathematics::Vector3(0.0f, 0.0f, 0.0f),
        Mathematics::Vector3(0.0f, 0.0f, 1.0f),
        Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const Mathematics::Matrix4x4 viewProj = proj * view;

    ClusterLODCullViewGPU viewGpu{};
    std::memcpy(viewGpu.viewProj, &viewProj[0][0], sizeof(viewGpu.viewProj));
    viewGpu.cameraPosAndNear[3] = 0.1f;
    viewGpu.viewportAndError[0] = static_cast<float>(kW);
    viewGpu.viewportAndError[1] = static_cast<float>(kH);
    viewGpu.viewportAndError[2] = 10.0f;
    viewGpu.viewportAndError[3] = proj[1][1] * static_cast<float>(kH) * 0.5f;

    ClusterLODInstanceGPU inst{};
    ClusterLODClusterGPU cluster{};
    cluster.boundSphere[2] = 10.0f; cluster.boundSphere[3] = 5.0f;
    cluster.geomRange[1] = 3u; cluster.geomRange[3] = 1u;
    const std::vector<ClusterLODVertexGPU> verts = {
        {{-4.0f, -4.0f, 10.0f, 0.5f}, {0.0f, 0.0f, -1.0f, 0.5f}},
        {{ 4.0f, -4.0f, 10.0f, 0.5f}, {0.0f, 0.0f, -1.0f, 0.5f}},
        {{ 0.0f,  4.0f, 10.0f, 0.5f}, {0.0f, 0.0f, -1.0f, 0.5f}},
    };
    const std::vector<uint32> indices = {0u, 1u, 2u};
    const ClusterLODVisibleClusterGPU visEntry{0u, 0u, 0u, 0u};
    const float depthVal = (proj[2].z * 10.0f + proj[3].z) / 10.0f;
    std::vector<uint32> visData(kW * kH * 2u, 0u);
    for (uint32 i = 0u; i < kW * kH; ++i)
    {
        visData[i * 2u + 0u] = FloatBits(depthVal);
        visData[i * 2u + 1u] = (1u << 7u);
    }

    auto runCase = [&](uint64 frameIdx, const ClusterLODVisMaterialGPU& mat, bool withOverrides) -> float
    {
        RenderGraph::RGFrame frame(m_Device.get(), &persistent, &transient, &ring);
        frame.BeginFrame(frameIdx);
        auto uploadBuf = [&](const char* name, const void* data, uint64 bytes, BufferUsage usage)
        {
            BufferDesc bd{};
            bd.size = bytes;
            bd.usage = static_cast<uint32>(usage | BufferUsage::TransferDst);
            bd.memoryUsage = BufferMemoryUsage::DeviceLocal;
            bd.debugName = name;
            const auto buf = frame.CreateBuffer(name, bd);
            const auto up = frame.AllocUpload(bytes, 16u);
            std::memcpy(up.Ptr, data, bytes);
            frame.AddPass(name, PassPhase::kEarlySetup,
                          [buf](RenderGraph::RGPassBuilder& b) { b.Write(buf, RenderGraph::RGBufferWrite::CopyDst); },
                          [buf, up, bytes](RenderGraph::RGContext& ctx) {
                              if (ctx.Cmd) ctx.Cmd->CopyBuffer(up.Buffer, ctx.GetBuffer(buf), bytes, up.Offset, 0u);
                          });
            return buf;
        };
        auto makeConstTex = [&](const char* name, float rVal)
        {
            TextureDesc td{};
            td.width = 1u; td.height = 1u; td.depth = 1u; td.mipLevels = 1u; td.arrayLayers = 1u; td.sampleCount = 1u;
            td.format = static_cast<uint32>(TextureFormat::R16G16B16A16_FLOAT);
            td.usage = static_cast<uint32>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
            td.debugName = name;
            const auto tex = frame.CreateTexture(name, td);
            const std::array<uint16, 4> px = {glm::packHalf1x16(rVal), 0u, 0u, glm::packHalf1x16(1.0f)};
            const auto up = frame.AllocUpload(sizeof(px), 16u);
            std::memcpy(up.Ptr, px.data(), sizeof(px));
            frame.AddPass(name, PassPhase::kEarlySetup,
                          [tex](RenderGraph::RGPassBuilder& b) { b.Write(tex, RenderGraph::RGTextureWrite::CopyDst); },
                          [tex, up](RenderGraph::RGContext& ctx) {
                              if (ctx.Cmd) ctx.Cmd->CopyBufferToTextureSubresource(up.Buffer, ctx.GetTexture(tex), 0u, 0u, 1u, 1u, up.Offset);
                          });
            return tex;
        };

        ClusterLODVisShadeInputs sin{};
        sin.ViewBuffer = uploadBuf("Ext.View", &viewGpu, sizeof(viewGpu), BufferUsage::Uniform);
        sin.ViewBufferBytes = sizeof(viewGpu);
        sin.InstancesBuffer = uploadBuf("Ext.Inst", &inst, sizeof(inst), BufferUsage::Storage);
        sin.InstancesBytes = sizeof(inst);
        sin.ClustersBuffer = uploadBuf("Ext.Clus", &cluster, sizeof(cluster), BufferUsage::Storage);
        sin.ClustersBytes = sizeof(cluster);
        sin.VerticesBuffer = uploadBuf("Ext.Vert", verts.data(), verts.size() * sizeof(ClusterLODVertexGPU), BufferUsage::Storage);
        sin.VerticesBytes = verts.size() * sizeof(ClusterLODVertexGPU);
        sin.IndicesBuffer = uploadBuf("Ext.Idx", indices.data(), indices.size() * sizeof(uint32), BufferUsage::Storage);
        sin.IndicesBytes = indices.size() * sizeof(uint32);
        sin.VisibleBuffer = uploadBuf("Ext.VisEntry", &visEntry, sizeof(visEntry), BufferUsage::Storage);
        sin.VisibleBytes = sizeof(visEntry);
        sin.VisBuffer = uploadBuf("Ext.VisData", visData.data(), visData.size() * sizeof(uint32), BufferUsage::Storage);
        sin.VisBufferBytes = visData.size() * sizeof(uint32);
        sin.MaterialsBuffer = uploadBuf("Ext.Mat", &mat, sizeof(mat), BufferUsage::Storage);
        sin.MaterialsBytes = sizeof(mat);
        sin.Width = kW;
        sin.Height = kH;
        sin.MaterialCount = 1u;
        sin.Params.SunDirectionAndIntensity = Mathematics::Vector4{0.0f, 0.0f, -1.0f, 2.0f};
        sin.Params.SunColorAndHasVsm = Mathematics::Vector4{1.0f, 1.0f, 1.0f, 0.0f};
        sin.Params.AmbientSkyAndGround = Mathematics::Vector4{0.05f, 0.05f, 0.05f, 1.0f};
        if (withOverrides)
        {
            sin.WrcIrradiance = makeConstTex("Ext.Wrc", 3.0f);
            sin.RestirDirect = makeConstTex("Ext.RestirDir", 2.0f);
            sin.RestirSpecular = makeConstTex("Ext.RestirSpec", 1.5f);
            sin.HasWrcGi = true;
            sin.HasRestirDirect = true;
            sin.HasRestirSpecular = true;
        }
        const ClusterLODVisShadeOutputs out = shadeFeature.DeclarePasses(frame, *m_Device, sin, {});
        const BufferHandle rb = m_Device->CreateReadbackBuffer(static_cast<uint64>(kW) * kH * 4u * sizeof(uint16));
        m_Buffers.push_back(rb);
        frame.RequireTransferUsage(out.ShadedColor, TextureUsage::TransferSrc);
        frame.AddPass("Ext.Read", PassPhase::kDefault,
                      [out](RenderGraph::RGPassBuilder& b) {
                          b.Read(out.ShadedColor, RenderGraph::RGTextureRead::CopySrc);
                          b.PreventCulling();
                      },
                      [out, rb, kW, kH](RenderGraph::RGContext& ctx) {
                          if (ctx.Cmd) ctx.Cmd->CopyTextureSubresourceToBuffer(ctx.GetTexture(out.ShadedColor), 0u, 0u, rb, kW, kH);
                      });
        frame.Execute();
        m_Device->WaitForIdle();
        const auto* px = static_cast<const uint16*>(m_Device->MapBuffer(rb));
        const size_t c = (kH / 2u) * kW + (kW / 2u);
        const float r = px ? glm::unpackHalf1x16(px[c * 4u + 0u]) : 0.0f;
        m_Device->UnmapBuffer(rb);
        return r;
    };

    ClusterLODVisMaterialGPU baseMat{};
    baseMat.BaseColorAndAlpha = Mathematics::Vector4{0.5f, 0.5f, 0.5f, 1.0f};
    baseMat.EmissiveAndRoughness = Mathematics::Vector4{0.0f, 0.0f, 0.0f, 0.4f};
    baseMat.MetallicAoAndFlags = Mathematics::Vector4{0.0f, 1.0f, 0.5f, 0.0f};

    ClusterLODVisMaterialGPU layeredMat = baseMat;
    layeredMat.CoatAndTransmission = Mathematics::Vector4{1.0f, 0.08f, 0.0f, 1.5f};
    layeredMat.SheenColorAndRoughness = Mathematics::Vector4{1.0f, 0.5f, 0.5f, 0.3f};
    layeredMat.SubsurfaceColorAndThickness = Mathematics::Vector4{1.0f, 0.2f, 0.2f, 1.0f};

    const float baseR = runCase(1ull, baseMat, false);
    const float layerR = runCase(2ull, layeredMat, false);
    const float overrideR = runCase(3ull, baseMat, true);
    EXPECT_GT(layerR, baseR + 0.01f) << "baseR=" << baseR << " layerR=" << layerR;
    EXPECT_GT(overrideR, baseR + 2.0f) << "baseR=" << baseR << " overrideR=" << overrideR;
}

TEST_F(ClusterLODSoftwareRasterTest, TranslucentClusterLODBlendsOverOpaqueWithoutOverwritingOpaqueBackground)
{
    constexpr uint32 kW = 16u;
    constexpr uint32 kH = 16u;
    ClusterLODVisPipelineFeature pipeFeature;

    RenderGraph::RGResourcePool persistent(m_Device.get());
    RenderGraph::RGTransientPool transient(m_Device.get());
    RenderGraph::RGUploadRing ring(m_Device.get(), 2u, 1024u * 1024u);

    const Mathematics::Matrix4x4 proj = Mathematics::MakePerspectiveLH_ZO_ReverseZ(1.04719755f, 1.0f, 0.1f, 100.0f);
    const Mathematics::Matrix4x4 view = Mathematics::MakeLookAtLH(
        Mathematics::Vector3(0.0f, 0.0f, 0.0f),
        Mathematics::Vector3(0.0f, 0.0f, 1.0f),
        Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const Mathematics::Matrix4x4 viewProj = proj * view;

    ClusterLODCullViewGPU viewGpu{};
    std::memcpy(viewGpu.viewProj, &viewProj[0][0], sizeof(viewGpu.viewProj));
    ClusterLODSoftwareRasterizer::ExtractReverseZFrustumPlanes(viewProj, viewGpu.frustumPlanes);
    viewGpu.cameraPosAndNear[3] = 0.1f;
    viewGpu.viewportAndError[0] = static_cast<float>(kW);
    viewGpu.viewportAndError[1] = static_cast<float>(kH);
    viewGpu.viewportAndError[2] = 10.0f;
    viewGpu.viewportAndError[3] = proj[1][1] * static_cast<float>(kH) * 0.5f;
    viewGpu.candidateAndHzb[0] = 2u;

    ClusterLODInstanceGPU opaqueInst{};
    opaqueInst.boundsScaleFlags[1] = static_cast<float>(kClusterLODInstFlagTwoSided);
    ClusterLODInstanceGPU transInst{};
    transInst.boundsScaleFlags[1] = static_cast<float>(kClusterLODInstFlagTwoSided | kClusterLODInstFlagTranslucent);
    const std::vector<ClusterLODInstanceGPU> instances = {opaqueInst, transInst};

    // Cluster 0: opaque blue at z=12. Cluster 1: closer translucent red at z=8.
    ClusterLODClusterGPU opaqueCluster{};
    opaqueCluster.boundSphere[2] = 12.0f; opaqueCluster.boundSphere[3] = 8.0f;
    opaqueCluster.geomRange[0] = 0u; opaqueCluster.geomRange[1] = 3u;
    opaqueCluster.geomRange[2] = 0u; opaqueCluster.geomRange[3] = 1u;
    ClusterLODClusterGPU transCluster{};
    transCluster.boundSphere[2] = 8.0f; transCluster.boundSphere[3] = 8.0f;
    transCluster.geomRange[0] = 3u; transCluster.geomRange[1] = 3u;
    transCluster.geomRange[2] = 3u; transCluster.geomRange[3] = 1u;
    const std::vector<ClusterLODClusterGPU> clusters = {opaqueCluster, transCluster};

    const std::vector<ClusterLODVertexGPU> verts = {
        {{-8.0f, -8.0f, 12.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f}},
        {{ 8.0f, -8.0f, 12.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f}},
        {{ 0.0f,  8.0f, 12.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f}},
        {{-8.0f, -8.0f,  8.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f}},
        {{ 8.0f, -8.0f,  8.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f}},
        {{ 0.0f,  8.0f,  8.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f}},
    };
    const std::vector<uint32> indices = {0u, 1u, 2u, 0u, 1u, 2u};
    const std::vector<ClusterLODVisibleClusterGPU> candidates = {{0u, 0u, 0u, 0u}, {1u, 1u, 0u, 1u}};

    ClusterLODVisMaterialGPU opaqueBlue{};
    opaqueBlue.BaseColorAndAlpha = Mathematics::Vector4{0.0f, 0.0f, 1.0f, 1.0f};
    opaqueBlue.EmissiveAndRoughness = Mathematics::Vector4{0.0f, 0.0f, 1.0f, 0.8f};
    ClusterLODVisMaterialGPU transRed{};
    transRed.BaseColorAndAlpha = Mathematics::Vector4{1.0f, 0.0f, 0.0f, 0.5f};
    transRed.EmissiveAndRoughness = Mathematics::Vector4{1.0f, 0.0f, 0.0f, 0.8f};
    transRed.TextureIndices[3] = (kClusterLODMatFlagTranslucent << 8u);
    const std::vector<ClusterLODVisMaterialGPU> mats = {opaqueBlue, transRed};

    const std::vector<ClusterLODTranslucentDraw> transDraws = {{1u, 1u, 3u, 1u, 8.0f}};
    // Behind-opaque draw at z=20 should be discarded by uOpaqueDepth.
    const std::vector<ClusterLODVertexGPU> vertsBehind = {
        verts[0], verts[1], verts[2],
        {{-8.0f, -8.0f, 20.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f}},
        {{ 8.0f, -8.0f, 20.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f}},
        {{ 0.0f,  8.0f, 20.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f}},
    };

    auto runPipeline = [&](uint64 frameIdx, const std::vector<ClusterLODVertexGPU>& vtx) -> std::array<float, 4>
    {
        RenderGraph::RGFrame frame(m_Device.get(), &persistent, &transient, &ring);
        frame.BeginFrame(frameIdx);
        auto up = [&](const char* name, const void* data, uint64 bytes, BufferUsage usage)
        {
            BufferDesc bd{};
            bd.size = bytes;
            bd.usage = static_cast<uint32>(usage | BufferUsage::TransferDst);
            bd.memoryUsage = BufferMemoryUsage::DeviceLocal;
            bd.debugName = name;
            const auto buf = frame.CreateBuffer(name, bd);
            const auto a = frame.AllocUpload(bytes, 16u);
            std::memcpy(a.Ptr, data, bytes);
            frame.AddPass(name, PassPhase::kEarlySetup,
                          [buf](RenderGraph::RGPassBuilder& b) { b.Write(buf, RenderGraph::RGBufferWrite::CopyDst); },
                          [buf, a, bytes](RenderGraph::RGContext& ctx) {
                              if (ctx.Cmd) ctx.Cmd->CopyBuffer(a.Buffer, ctx.GetBuffer(buf), bytes, a.Offset, 0u);
                          });
            return buf;
        };

        ClusterLODVisPipelineInputs in{};
        in.ViewBuffer = up("Tr.View", &viewGpu, sizeof(viewGpu), BufferUsage::Uniform);
        in.ViewBufferBytes = sizeof(viewGpu);
        in.InstancesBuffer = up("Tr.Inst", instances.data(), instances.size() * sizeof(ClusterLODInstanceGPU), BufferUsage::Storage);
        in.InstancesBytes = instances.size() * sizeof(ClusterLODInstanceGPU);
        in.ClustersBuffer = up("Tr.Clus", clusters.data(), clusters.size() * sizeof(ClusterLODClusterGPU), BufferUsage::Storage);
        in.ClustersBytes = clusters.size() * sizeof(ClusterLODClusterGPU);
        in.CandidatesBuffer = up("Tr.Cand", candidates.data(), candidates.size() * sizeof(ClusterLODVisibleClusterGPU), BufferUsage::Storage);
        in.CandidatesBytes = candidates.size() * sizeof(ClusterLODVisibleClusterGPU);
        in.VerticesBuffer = up("Tr.Vert", vtx.data(), vtx.size() * sizeof(ClusterLODVertexGPU), BufferUsage::Storage);
        in.VerticesBytes = vtx.size() * sizeof(ClusterLODVertexGPU);
        in.IndicesBuffer = up("Tr.Idx", indices.data(), indices.size() * sizeof(uint32), BufferUsage::Storage);
        in.IndicesBytes = indices.size() * sizeof(uint32);
        in.MaterialsBuffer = up("Tr.Mat", mats.data(), mats.size() * sizeof(ClusterLODVisMaterialGPU), BufferUsage::Storage);
        in.MaterialsBytes = mats.size() * sizeof(ClusterLODVisMaterialGPU);
        in.TranslucentDraws = transDraws;
        in.CandidateCount = static_cast<uint32>(candidates.size());
        in.MaterialCount = static_cast<uint32>(mats.size());
        in.Width = kW;
        in.Height = kH;
        in.PreferMeshShaders = false;
        in.Params.SunDirectionAndIntensity = Mathematics::Vector4{0.0f, 0.0f, -1.0f, 0.0f};
        in.Params.AmbientSkyAndGround = Mathematics::Vector4{0.0f, 0.0f, 0.0f, 1.0f};

        const ClusterLODVisPipelineOutputs out = pipeFeature.DeclarePasses(frame, *m_Device, in);
        const BufferHandle rb = m_Device->CreateReadbackBuffer(static_cast<uint64>(kW) * kH * 4u * sizeof(uint16));
        m_Buffers.push_back(rb);
        frame.RequireTransferUsage(out.ShadedColor, TextureUsage::TransferSrc);
        frame.AddPass("Tr.Read", PassPhase::kDefault,
                      [out](RenderGraph::RGPassBuilder& b) {
                          b.Read(out.ShadedColor, RenderGraph::RGTextureRead::CopySrc);
                          b.PreventCulling();
                      },
                      [out, rb, kW, kH](RenderGraph::RGContext& ctx) {
                          if (ctx.Cmd) ctx.Cmd->CopyTextureSubresourceToBuffer(ctx.GetTexture(out.ShadedColor), 0u, 0u, rb, kW, kH);
                      });
        frame.Execute();
        m_Device->WaitForIdle();
        const auto* px = static_cast<const uint16*>(m_Device->MapBuffer(rb));
        const size_t c = (kH / 2u) * kW + (kW / 2u);
        std::array<float, 4> rgba{};
        if (px)
            for (int k = 0; k < 4; ++k) rgba[k] = glm::unpackHalf1x16(px[c * 4u + k]);
        m_Device->UnmapBuffer(rb);
        return rgba;
    };

    const auto blended = runPipeline(1ull, verts);
    const auto occluded = runPipeline(2ull, vertsBehind);
    EXPECT_GT(blended[0], 0.3f) << "closer translucent red should contribute R";
    EXPECT_GT(blended[2], 0.3f) << "opaque blue background should show through";
    EXPECT_NEAR(occluded[0], 0.0f, 0.05f) << "translucent behind opaque must be discarded by uOpaqueDepth";
    EXPECT_GT(occluded[2], 0.8f);
}

TEST(ClusterLODFoliageTests, AlphaCutoutTrimsTransparentBorderAndBuildsSparseVoxelBrick)
{
    constexpr uint32 kTex = 16u;
    std::vector<uint8> rgba(kTex * kTex * 4u, 0u);
    for (uint32 y = 4u; y <= 11u; ++y)
    {
        for (uint32 x = 4u; x <= 11u; ++x)
        {
            const size_t base = (static_cast<size_t>(y) * kTex + x) * 4u;
            rgba[base + 0u] = 40u;
            rgba[base + 1u] = 180u;
            rgba[base + 2u] = 50u;
            rgba[base + 3u] = 255u;
        }
    }

    const AlphaCutoutRect rect = ComputeTightAlphaRect(rgba, kTex, kTex, 0.5f, 1u);
    ASSERT_TRUE(rect.FoundOpaque);
    EXPECT_NEAR(rect.UMin, 3.0f / 16.0f, 1.0e-5f);
    EXPECT_NEAR(rect.VMin, 3.0f / 16.0f, 1.0e-5f);
    EXPECT_NEAR(rect.UMax, 13.0f / 16.0f, 1.0e-5f);
    EXPECT_NEAR(rect.VMax, 13.0f / 16.0f, 1.0e-5f);
    EXPECT_GT(rect.AreaSavedRatio, 0.5f);

    std::vector<Vertex> quad(4u);
    quad[0].Position[0] = -1.0f; quad[0].Position[1] = -1.0f; quad[0].TexCoords[0] = 0.0f; quad[0].TexCoords[1] = 0.0f;
    quad[1].Position[0] =  1.0f; quad[1].Position[1] = -1.0f; quad[1].TexCoords[0] = 1.0f; quad[1].TexCoords[1] = 0.0f;
    quad[2].Position[0] = -1.0f; quad[2].Position[1] =  1.0f; quad[2].TexCoords[0] = 0.0f; quad[2].TexCoords[1] = 1.0f;
    quad[3].Position[0] =  1.0f; quad[3].Position[1] =  1.0f; quad[3].TexCoords[0] = 1.0f; quad[3].TexCoords[1] = 1.0f;
    const std::vector<uint32> indices{0u, 1u, 2u, 2u, 1u, 3u};

    const ClusterLODVoxelBrickGPU brick = BuildClusterLODVoxelBrick(
        quad, indices,
        Mathematics::Vector3(-1.0f, -1.0f, -0.5f),
        Mathematics::Vector3(1.0f, 1.0f, 0.5f),
        rgba, kTex, kTex, 0.5f, 7u);
    EXPECT_NE(brick.FlagsAndAlpha & kClusterLODVoxelFlagValid, 0u);
    EXPECT_EQ((brick.FlagsAndAlpha >> 8u) & 0xFFFFu, 7u);
    const uint32 occupied = CountOccupiedVoxels(brick);
    EXPECT_GT(occupied, 0u);
    EXPECT_LT(occupied, 64u); // Transparent border leaves corner voxels empty.
    EXPECT_EQ(brick.OccupancyLo & 1u, 0u); // Corner voxel (0,0,0) is transparent.

    ASSERT_TRUE(TrimAlphaCutoutQuadPositionsAndUvs(quad, rect));
    EXPECT_NEAR(quad[0].Position[0], -1.0f + 2.0f * rect.UMin, 1.0e-5f);
    EXPECT_NEAR(quad[3].Position[0], -1.0f + 2.0f * rect.UMax, 1.0e-5f);
    EXPECT_NEAR(quad[0].TexCoords[0], rect.UMin, 1.0e-5f);
    EXPECT_NEAR(quad[3].TexCoords[1], rect.VMax, 1.0e-5f);
}

TEST_F(ClusterLODSoftwareRasterTest, VoxelBrickClusterRendersAndStampsVisibilityWithoutTriangles)
{
    constexpr uint32 kW = 64u;
    constexpr uint32 kH = 64u;

    const Mathematics::Matrix4x4 vp = Mathematics::Matrix4x4::Identity();
    ClusterLODCullViewGPU view{};
    std::memcpy(view.viewProj, vp.Data(), sizeof(view.viewProj));
    view.viewportAndError[0] = static_cast<float>(kW);
    view.viewportAndError[1] = static_cast<float>(kH);

    ClusterLODInstanceGPU inst{};
    ClusterLODClusterGPU cluster{};
    const uint32 clusFlags = kClusterLODFlagVoxelBrick;
    std::memcpy(&cluster.lodErrorAndFlags[3], &clusFlags, sizeof(clusFlags));

    // Occupy voxel (vx=2, vy=2, vz=2 -> bit 42), centered inside NDC [-0.5, 0.5]^2 at depth 0.5625.
    ClusterLODVoxelBrickGPU brick{};
    brick.AabbMinAndVoxelSizeX = Mathematics::Vector4(-0.5f, -0.5f, 0.25f, 0.25f);
    brick.OccupancyLo = 0u;
    brick.OccupancyHi = 1u << (42u - 32u);
    brick.VoxelSizeYZPacked =
        static_cast<uint32>(Mathematics::FloatToHalf(0.25f)) |
        (static_cast<uint32>(Mathematics::FloatToHalf(0.125f)) << 16u);
    brick.FlagsAndAlpha = 255u | kClusterLODVoxelFlagValid;

    ClusterLODCullStateGPU cullState{};
    cullState.swCount = 1u;
    cullState.visibleCapacity = 1u;
    const ClusterLODVisibleClusterGPU visEntry{0u, 0u, 0u, 0u};
    const ClusterLODVertexGPU dummyVert{};
    const uint32 dummyIdx = 0u;
    const std::vector<uint32> zeros(static_cast<size_t>(kW) * kH * 2u, 0u);

    const auto upload = [this](const void* data, uint64 bytes, BufferUsage usage) -> BufferHandle
    {
        return MakeBuffer(data, bytes, usage, BufferMemoryUsage::Upload);
    };
    const BufferHandle viewBuf = upload(&view, sizeof(view), BufferUsage::Uniform);
    const BufferHandle instBuf = upload(&inst, sizeof(inst), BufferUsage::Storage);
    const BufferHandle clusBuf = upload(&cluster, sizeof(cluster), BufferUsage::Storage);
    const BufferHandle vertBuf = upload(&dummyVert, sizeof(dummyVert), BufferUsage::Storage);
    const BufferHandle idxBuf = upload(&dummyIdx, sizeof(dummyIdx), BufferUsage::Storage);
    const BufferHandle stateBuf = upload(&cullState, sizeof(cullState), BufferUsage::Storage);
    const BufferHandle visListBuf = upload(&visEntry, sizeof(visEntry), BufferUsage::Storage);
    const BufferHandle brickBuf = upload(&brick, sizeof(brick), BufferUsage::Storage);
    const BufferHandle visDataBuf = upload(zeros.data(), zeros.size() * sizeof(uint32),
                                           static_cast<BufferUsage>(static_cast<uint32>(BufferUsage::Storage) |
                                                                    static_cast<uint32>(BufferUsage::TransferSrc)));
    const BufferHandle rbBuf = MakeBuffer(nullptr, zeros.size() * sizeof(uint32),
                                          BufferUsage::TransferDst,
                                          BufferMemoryUsage::Readback);

    ClusterLODSoftwareRasterInputs rin{};
    rin.ViewBuffer = viewBuf;
    rin.InstancesBuffer = instBuf; rin.InstancesSize = sizeof(inst);
    rin.ClustersBuffer = clusBuf; rin.ClustersSize = sizeof(cluster);
    rin.VerticesBuffer = vertBuf; rin.VerticesSize = sizeof(dummyVert);
    rin.IndicesBuffer = idxBuf; rin.IndicesSize = sizeof(dummyIdx);
    rin.StateBuffer = stateBuf;
    rin.VisibleBuffer = visListBuf; rin.VisibleSize = sizeof(visEntry);
    rin.VoxelBricksBuffer = brickBuf; rin.VoxelBricksSize = sizeof(brick); rin.VoxelBrickCount = 1u;
    rin.VisBuffer = visDataBuf; rin.VisBufferSize = zeros.size() * sizeof(uint32);
    rin.MaxSwWorkgroups = 1u;
    rin.Width = kW;
    rin.Height = kH;

    auto cl = m_Device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    m_Rasterizer.RecordSoftwareRasterPass(*cl, rin, 0u);
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(visDataBuf, ResourceState::UnorderedAccess, ResourceState::UnorderedAccess));
    m_Rasterizer.RecordSoftwareRasterPass(*cl, rin, 1u);
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(visDataBuf, ResourceState::UnorderedAccess, ResourceState::CopySource));
    cl->CopyBuffer(visDataBuf, rbBuf, zeros.size() * sizeof(uint32));
    cl->End();
    m_Device->ExecuteCommandLists({cl.get()});
    m_Device->WaitForIdle();

    const auto* out = static_cast<const uint32*>(m_Device->MapBuffer(rbBuf));
    ASSERT_NE(out, nullptr);
    uint32 depthHits = 0u;
    uint32 visHits = 0u;
    const size_t pxCount = static_cast<size_t>(kW) * kH;
    for (size_t i = 0u; i < pxCount; ++i)
    {
        if (out[i] != 0u) ++depthHits;
        if (out[pxCount + i] != 0u) ++visHits;
    }
    EXPECT_GT(depthHits, 0u);
    EXPECT_EQ(visHits, depthHits);
    EXPECT_EQ(out[0u], 0u); // Top-left corner stays empty.
    m_Device->UnmapBuffer(rbBuf);
}

TEST_F(ClusterLODSoftwareRasterTest, CameraCutRelaxesErrorAndDisablesPhase1HzbThenDecays)
{
    ClusterLODCameraCutState state{};
    const auto first = AdvanceClusterLODCameraCut(
        state, Mathematics::WorldPosition{0.0, 0.0, 0.0}, Mathematics::Vector3{0.0f, 0.0f, 1.0f});
    EXPECT_TRUE(first.IsCutFrame);
    EXPECT_TRUE(first.DisablePhase1Hzb);
    EXPECT_NEAR(first.RenderErrorScale, 1.93f, 1e-4f);

    // Small steady motion keeps Phase-1 HZB enabled and decays relaxation back to 1.0 by frame 6.
    const auto age1 = AdvanceClusterLODCameraCut(
        state, Mathematics::WorldPosition{0.1, 0.0, 0.0}, Mathematics::Vector3{0.0f, 0.0f, 1.0f});
    EXPECT_FALSE(age1.IsCutFrame);
    EXPECT_FALSE(age1.DisablePhase1Hzb);
    EXPECT_NEAR(age1.RenderErrorScale, 1.93f, 1e-4f);

    ClusterLODCameraCutResult last{};
    for (int i = 0; i < 6; ++i)
    {
        last = AdvanceClusterLODCameraCut(
            state, Mathematics::WorldPosition{0.1 + 0.05 * i, 0.0, 0.0}, Mathematics::Vector3{0.0f, 0.0f, 1.0f});
    }
    EXPECT_FALSE(last.IsCutFrame);
    EXPECT_NEAR(last.RenderErrorScale, 1.0f, 1e-4f);

    // Position jump > 4 m triggers a cut.
    const auto jumped = AdvanceClusterLODCameraCut(
        state, Mathematics::WorldPosition{10.0, 0.0, 0.0}, Mathematics::Vector3{0.0f, 0.0f, 1.0f});
    EXPECT_TRUE(jumped.IsCutFrame);
    EXPECT_TRUE(jumped.DisablePhase1Hzb);
    EXPECT_NEAR(jumped.RenderErrorScale, 1.93f, 1e-4f);

    // Orientation snap triggers a cut even with no translation.
    const auto snapped = AdvanceClusterLODCameraCut(
        state, Mathematics::WorldPosition{10.0, 0.0, 0.0}, Mathematics::Vector3{1.0f, 0.0f, 0.0f});
    EXPECT_TRUE(snapped.IsCutFrame);
    EXPECT_TRUE(snapped.DisablePhase1Hzb);
}

TEST_F(ClusterLODSoftwareRasterTest, DagTraverseRequestsPagesUnderUnrelaxedThresholdDuringCut)
{
    constexpr uint32 kW = 128u;
    constexpr uint32 kH = 128u;
    const Mathematics::Matrix4x4 proj = Mathematics::MakePerspectiveLH_ZO_ReverseZ(1.04719755f, 1.0f, 0.1f, 500.0f);
    const Mathematics::Matrix4x4 view = Mathematics::MakeLookAtLH(
        Mathematics::Vector3(0.0f, 0.0f, 0.0f),
        Mathematics::Vector3(0.0f, 0.0f, 1.0f),
        Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const Mathematics::Matrix4x4 viewProj = proj * view;

    ClusterLODCullViewGPU viewGpu{};
    std::memcpy(viewGpu.viewProj, &viewProj[0][0], sizeof(viewGpu.viewProj));
    ClusterLODSoftwareRasterizer::ExtractReverseZFrustumPlanes(viewProj, viewGpu.frustumPlanes);
    viewGpu.cameraPosAndNear[3] = 0.1f;
    viewGpu.viewportAndError[0] = static_cast<float>(kW);
    viewGpu.viewportAndError[1] = static_cast<float>(kH);
    viewGpu.viewportAndError[2] = 1000.0f; // Heavily relaxed render threshold
    viewGpu.viewportAndError[3] = proj[1][1] * static_cast<float>(kH) * 0.5f;
    viewGpu.candidateAndHzb[0] = 1u;
    viewGpu.candidateAndHzb[1] = 0u;
    viewGpu.candidateAndHzb[2] = 0u;
    viewGpu.extraParams[0] = kClusterLODSoftwareMaxDiameterPx;
    viewGpu.extraParams[3] = 1.0f; // Unrelaxed page-request threshold

    ClusterLODInstanceGPU inst{};
    ClusterLODNodeGPU root{};
    root.boundSphere[2] = 10.0f;
    root.boundSphere[3] = 1.0f;
    root.lodSphere[2] = 10.0f;
    root.lodSphere[3] = 5.0f; // Projected error > 1.0 px, < 1000.0 px
    root.childAndPage[0] = 0u;
    root.childAndPage[1] = 2u; // Has children, not installed
    root.childAndPage[2] = 0u;
    root.childAndPage[3] = 0u;
    root.pageInfo[0] = 3u; // Page slot 3

    ClusterLODDagQueueItemGPU seed{0u, 0u, 0u, 0u};
    ClusterLODDagStateGPU dagState{};
    dagState.inCount = 1u;
    dagState.maxQueueCapacity = 16u;
    dagState.maxCandidateCapacity = 16u;
    dagState.maxRetryCapacity = 16u;
    const std::vector<ClusterLODDagQueueItemGPU> zeroQueue(16u);
    const std::vector<ClusterLODVisibleClusterGPU> zeroCand(16u);
    const std::vector<uint32> zeroReqs(8u, 0u);
    const std::vector<uint32> zeroVisited(8u, 0u);

    const BufferHandle viewBuf = MakeBuffer(&viewGpu, sizeof(viewGpu), BufferUsage::Uniform, BufferMemoryUsage::Upload);
    const BufferHandle instBuf = MakeBuffer(&inst, sizeof(inst), BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle nodeBuf = MakeBuffer(&root, sizeof(root), BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle qInBuf = MakeBuffer(&seed, sizeof(seed), BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle stateBuf = MakeBuffer(&dagState, sizeof(dagState), BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle qOutBuf = MakeBuffer(zeroQueue.data(), zeroQueue.size() * sizeof(ClusterLODDagQueueItemGPU),
                                            BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle candBuf = MakeBuffer(zeroCand.data(), zeroCand.size() * sizeof(ClusterLODVisibleClusterGPU),
                                            BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle reqBuf = MakeBuffer(zeroReqs.data(), zeroReqs.size() * sizeof(uint32),
                                           BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle visitedBuf = MakeBuffer(zeroVisited.data(), zeroVisited.size() * sizeof(uint32),
                                               BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle reqReadback = m_Device->CreateReadbackBuffer(8u * sizeof(uint32));
    m_Buffers.push_back(reqReadback);

    ClusterLODDagTraverseInputs din{};
    din.ViewBuffer = viewBuf;
    din.InstancesBuffer = instBuf;
    din.InstancesSize = sizeof(inst);
    din.NodesBuffer = nodeBuf;
    din.NodesSize = sizeof(root);
    din.QueueInBuffer = qInBuf;
    din.QueueInSize = sizeof(seed);
    din.HzbTexture = MakeZeroHzb();
    din.HzbSampler = m_PointSampler;
    din.DagStateBuffer = stateBuf;
    din.QueueOutBuffer = qOutBuf;
    din.QueueOutSize = zeroQueue.size() * sizeof(ClusterLODDagQueueItemGPU);
    din.CandidatesOutBuffer = candBuf;
    din.CandidatesOutSize = zeroCand.size() * sizeof(ClusterLODVisibleClusterGPU);
    din.PageRequestsBuffer = reqBuf;
    din.PageRequestsSize = 8u * sizeof(uint32);
    din.VisitedNodesBuffer = visitedBuf;
    din.VisitedNodesSize = 8u * sizeof(uint32);

    auto cl = m_Device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    m_Rasterizer.RecordDagTraverse(*cl, din, 1u);
    cl->Barrier(ResourceBarrier::CreateBufferBarrier(reqBuf, ResourceState::UnorderedAccess, ResourceState::CopySource));
    cl->CopyBuffer(reqBuf, reqReadback, 8u * sizeof(uint32));
    cl->End();
    m_Device->ExecuteCommandLists({cl.get()});
    m_Device->WaitForIdle();

    const auto* reqs = static_cast<const uint32*>(m_Device->MapBuffer(reqReadback));
    ASSERT_NE(reqs, nullptr);
    EXPECT_GE(reqs[3], 2u) << "Page request must use unrelaxed extraParams.w during camera-cut relaxation";
    m_Device->UnmapBuffer(reqReadback);
}

TEST(ClusterLODNormalConeTests, BuildClusterLODUnitPayloadPopulatesAndDisablesCones)
{
    Mesh flat{};
    flat.Vertices.resize(3);
    flat.Vertices[0].Position[0] = -1.0f; flat.Vertices[0].Position[1] = -1.0f; flat.Vertices[0].Position[2] = 1.0f;
    flat.Vertices[1].Position[0] =  1.0f; flat.Vertices[1].Position[1] = -1.0f; flat.Vertices[1].Position[2] = 1.0f;
    flat.Vertices[2].Position[0] =  0.0f; flat.Vertices[2].Position[1] =  1.0f; flat.Vertices[2].Position[2] = 1.0f;
    flat.Indices = {0u, 1u, 2u};

    ClusterLODGpuUnitPayload flatPayload{};
    BuildClusterLODUnitPayload(flat, 0.0f, 1.0e9f, 0u, false, flatPayload);
    ASSERT_EQ(flatPayload.Clusters.size(), 1u);
    const uint32 packed = flatPayload.Clusters[0].coneAndReserved[0];
    EXPECT_NE(packed, kMeshletConeDisabled);
    EXPECT_LT(static_cast<int8_t>((packed >> 16u) & 0xFFu), -120);

    Mesh opposing = flat;
    opposing.Indices = {0u, 1u, 2u, 0u, 2u, 1u};
    ClusterLODGpuUnitPayload opposingPayload{};
    BuildClusterLODUnitPayload(opposing, 0.0f, 1.0e9f, 0u, false, opposingPayload);
    ASSERT_EQ(opposingPayload.Clusters.size(), 1u);
    EXPECT_EQ(opposingPayload.Clusters[0].coneAndReserved[0], kMeshletConeDisabled);
}

} // namespace
