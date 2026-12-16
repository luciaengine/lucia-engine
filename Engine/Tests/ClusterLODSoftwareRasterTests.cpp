// GPU tests for ClusterLODSoftwareRasterizer: dual-ended SW/HW culling + page request priority,
// 2-pass Reverse-Z atomicMax SW compute rasterization, and octahedral normal + UV attribute resolve.
#include <gtest/gtest.h>

#include "Assets/ClusterLOD/MeshClusterLODAsset.h"
#include "Assets/MeshLODGenerator.h"
#include "ClusterLODTestMesh.h"
#include "Engine/Rendering/ClusterLOD/ClusterLODGpuBuilder.h"
#include "Engine/Rendering/ClusterLOD/ClusterLODSoftwareRaster.h"
#include "Engine/Rendering/Pipeline/Nodes/EngineNodeTypes.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "FileSystem/SharedFileRead.h"
#include "HeldPipelineBuilds.h"
#include "TestTempDir.h"
#include "Mathematics/MatrixOps.h"
#include "Mathematics/Octahedral.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/DeviceFormatting.h"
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

} // namespace
