// Verifies Includes/hzb_screen_trace.glsl exact cell-boundary Reverse-Z Hi-Z DDA on the GPU.
// Skips ONLY when no Vulkan device is available.

#include "Mathematics/MatrixOps.h"
#include "Rendering/Common/Utils.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "StagedTestPaths.h"
#include "TestDeviceHelper.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <vector>

#include <gtest/gtest.h>

using namespace GameEngine;
using namespace GameEngine::Rendering;

namespace
{

constexpr uint32_t kExtent = 64u;
constexpr uint32_t kMipLevels = 7u; // 64 -> 1
constexpr float kNearPlane = 0.1f;
constexpr float kFarPlane = 1000.0f;
constexpr float kFovY = 1.04719755f; // 60 deg

float RawDepthForEyeZ(const Mathematics::Matrix4x4& proj, float eyeZ)
{
    // LH Reverse-Z perspective: clip = proj * (0, 0, eyeZ, 1), ndc.z = clip.z / clip.w.
    const float clipZ = proj[2].z * eyeZ + proj[3].z;
    const float clipW = proj[2].w * eyeZ + proj[3].w;
    return clipZ / clipW;
}

class HzbScreenTraceTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        m_Device = CreateVulkanDeviceFast();
        if (!m_Device)
            GTEST_SKIP() << "No Vulkan device available";

        const std::vector<uint8_t> spv = Utils::ReadFile(
            (TestPaths::StagedRoot() / "Shaders" / "hzb_screen_trace_test.comp.spv").string());
        ASSERT_FALSE(spv.empty()) << "Missing staged hzb_screen_trace_test.comp.spv";

        DescriptorBinding b0{};
        b0.binding = 0;
        b0.type = DescriptorType::CombinedImageSampler;
        b0.count = 1;
        b0.shaderStages = kShaderStageCompute;

        DescriptorBinding b1{};
        b1.binding = 1;
        b1.type = DescriptorType::StorageBuffer;
        b1.count = 1;
        b1.shaderStages = kShaderStageCompute;

        m_Layout.debugName = "HzbScreenTraceProbe.Set0";
        m_Layout.bindings = {b0, b1};

        ComputePipelineDesc cd{};
        cd.ComputeShader = std::make_shared<const std::vector<uint8_t>>(spv);
        cd.DescriptorSetLayouts.push_back(m_Device->InternDescriptorSetLayout(m_Layout));
        cd.PushConstants.Size = sizeof(uint32_t) * 4u;
        cd.PushConstants.StageMask = kShaderStageCompute;
        cd.DebugName = "HzbScreenTraceProbe";
        m_Pipeline = m_Device->GetOrCreateComputePipeline(m_Device->InternComputePipeline(cd));
        ASSERT_TRUE(m_Pipeline.IsValid());

        m_Sampler = m_Device->CreateSampler(SamplerDesc::PointClamp("HzbScreenTraceProbe"));
        ASSERT_TRUE(m_Sampler.IsValid());
    }

    void TearDown() override
    {
        if (!m_Device)
            return;
        m_Device->WaitForIdle();
        for (TextureHandle t : m_Textures)
            m_Device->DestroyTexture(t);
        for (BufferHandle b : m_Buffers)
            m_Device->DestroyBuffer(b);
        if (m_Sampler.IsValid())
            m_Device->DestroySampler(m_Sampler);
        m_Device->Shutdown();
    }

    TextureHandle CreateDepthPyramid(const std::vector<float>& mip0)
    {
        TextureDesc td{};
        td.width = kExtent;
        td.height = kExtent;
        td.mipLevels = kMipLevels;
        td.format = static_cast<uint32_t>(TextureFormat::R32_FLOAT);
        td.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
        td.debugName = "HzbScreenTrace.Pyramid";
        const TextureHandle tex = m_Device->CreateTexture(td);
        EXPECT_TRUE(tex.IsValid());
        m_Textures.push_back(tex);

        std::vector<std::vector<float>> mips(kMipLevels);
        mips[0] = mip0;
        for (uint32_t mip = 1u; mip < kMipLevels; ++mip)
        {
            const uint32_t prevW = kExtent >> (mip - 1u);
            const uint32_t w = kExtent >> mip;
            mips[mip].resize(static_cast<size_t>(w) * w, 0.0f);
            for (uint32_t y = 0u; y < w; ++y)
            {
                for (uint32_t x = 0u; x < w; ++x)
                {
                    const float a = mips[mip - 1u][(y * 2u) * prevW + (x * 2u)];
                    const float b = mips[mip - 1u][(y * 2u) * prevW + (x * 2u + 1u)];
                    const float c = mips[mip - 1u][(y * 2u + 1u) * prevW + (x * 2u)];
                    const float d = mips[mip - 1u][(y * 2u + 1u) * prevW + (x * 2u + 1u)];
                    // MAX reduction = nearest Reverse-Z surface per tile.
                    mips[mip][y * w + x] = std::max(std::max(a, b), std::max(c, d));
                }
            }
        }

        auto cl = m_Device->CreateCommandList(IDevice::QueueType::Graphics);
        cl->Begin();
        cl->Barrier(ResourceBarrier::CreateTextureBarrier(tex, ResourceState::Undefined, ResourceState::CopyDest));
        for (uint32_t mip = 0u; mip < kMipLevels; ++mip)
        {
            const uint32_t w = kExtent >> mip;
            const size_t bytes = mips[mip].size() * sizeof(float);
            BufferDesc sd{};
            sd.size = bytes;
            sd.usage = static_cast<uint32_t>(BufferUsage::TransferSrc);
            sd.memoryUsage = BufferMemoryUsage::Upload;
            const BufferHandle staging = m_Device->CreateBuffer(sd);
            m_Buffers.push_back(staging);
            void* mapped = m_Device->MapBuffer(staging);
            std::memcpy(mapped, mips[mip].data(), bytes);
            m_Device->UnmapBuffer(staging);
            cl->CopyBufferToTextureSubresource(staging, tex, mip, 0, w, w);
        }
        cl->Barrier(ResourceBarrier::CreateTextureBarrier(tex, ResourceState::CopyDest, ResourceState::ShaderResource));
        cl->End();
        m_Device->ExecuteCommandLists({cl.get()});
        m_Device->WaitForIdle();
        return tex;
    }

    struct Query
    {
        Mathematics::Vector3 Origin;
        Mathematics::Vector3 Direction;
    };

    struct Result
    {
        bool Hit = false;
        float T = 0.0f;
        float U = 0.0f;
        float V = 0.0f;
        float Weight = 0.0f;
    };

    std::vector<Result> RunTraces(TextureHandle pyramid, const Mathematics::Matrix4x4& proj,
                                  const std::vector<Query>& queries, float maxDistance = 50.0f,
                                  float thickness = 0.25f, uint32_t maxSteps = 64u)
    {
        // Header = 4 (mat4) + 3 (depthTerms, viewportRect, params) = 7 vec4s.
        struct GpuHeader
        {
            float viewProj[16];
            float depthTerms[4];
            float viewportRect[4];
            float params[4];
        };
        const size_t slotCount = queries.size() * 4u;
        const size_t bytes = sizeof(GpuHeader) + slotCount * sizeof(float) * 4u;

        BufferDesc bd{};
        bd.size = bytes;
        bd.usage = static_cast<uint32_t>(BufferUsage::Storage) | static_cast<uint32_t>(BufferUsage::TransferSrc) |
                   static_cast<uint32_t>(BufferUsage::TransferDst);
        bd.memoryUsage = BufferMemoryUsage::Readback;
        bd.flags = BufferCreateFlags::PersistentlyMapped;
        const BufferHandle buffer = m_Device->CreateBuffer(bd);
        m_Buffers.push_back(buffer);

        GpuHeader header{};
        for (int col = 0; col < 4; ++col)
        {
            header.viewProj[col * 4 + 0] = proj[col].x;
            header.viewProj[col * 4 + 1] = proj[col].y;
            header.viewProj[col * 4 + 2] = proj[col].z;
            header.viewProj[col * 4 + 3] = proj[col].w;
        }
        header.depthTerms[0] = proj[2].z;
        header.depthTerms[1] = proj[3].z;
        header.depthTerms[2] = proj[2].w;
        header.depthTerms[3] = proj[3].w;
        header.viewportRect[0] = 0.0f;
        header.viewportRect[1] = 0.0f;
        header.viewportRect[2] = 1.0f;
        header.viewportRect[3] = 1.0f;
        header.params[0] = kNearPlane;
        header.params[1] = maxDistance;
        header.params[2] = thickness;
        header.params[3] = static_cast<float>(maxSteps);

        std::vector<uint8_t> payload(bytes, 0);
        std::memcpy(payload.data(), &header, sizeof(GpuHeader));
        auto* slots = reinterpret_cast<float*>(payload.data() + sizeof(GpuHeader));
        for (size_t i = 0; i < queries.size(); ++i)
        {
            slots[i * 16u + 0] = queries[i].Origin.x;
            slots[i * 16u + 1] = queries[i].Origin.y;
            slots[i * 16u + 2] = queries[i].Origin.z;
            slots[i * 16u + 4] = queries[i].Direction.x;
            slots[i * 16u + 5] = queries[i].Direction.y;
            slots[i * 16u + 6] = queries[i].Direction.z;
        }
        m_Device->UpdateBuffer(buffer, 0, bytes, payload.data());

        DescriptorSetDesc dsd{};
        dsd.layout = m_Layout;
        dsd.transient = true;
        const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsd);
        m_Device->UpdateCombinedImageSamplerBinding(ds, 0, pyramid, m_Sampler);
        m_Device->UpdateStorageBufferBinding(ds, 1, buffer, 0, bytes);

        auto cl = m_Device->CreateCommandList(IDevice::QueueType::Graphics);
        cl->Begin();
        cl->SetPipeline(m_Pipeline);
        cl->BindDescriptorSet(0, ds, m_Pipeline);
        const std::array<uint32_t, 4> pc{static_cast<uint32_t>(queries.size()), 0u, 0u, 0u};
        cl->SetPushConstants(pc);
        cl->Dispatch(1, 1, 1);
        cl->End();
        m_Device->ExecuteCommandLists({cl.get()});
        m_Device->WaitForIdle();

        const auto* outBytes = static_cast<const uint8_t*>(m_Device->MapBuffer(buffer));
        const auto* outSlots = reinterpret_cast<const float*>(outBytes + sizeof(GpuHeader));
        std::vector<Result> results(queries.size());
        for (size_t i = 0; i < queries.size(); ++i)
        {
            results[i].Hit = outSlots[i * 16u + 8] > 0.5f;
            results[i].T = outSlots[i * 16u + 9];
            results[i].U = outSlots[i * 16u + 10];
            results[i].V = outSlots[i * 16u + 11];
            results[i].Weight = outSlots[i * 16u + 12];
        }
        m_Device->UnmapBuffer(buffer);
        return results;
    }

    std::unique_ptr<IDevice> m_Device;
    DescriptorSetLayoutDesc m_Layout;
    PipelineHandle m_Pipeline;
    SamplerHandle m_Sampler;
    std::vector<TextureHandle> m_Textures;
    std::vector<BufferHandle> m_Buffers;
};

TEST_F(HzbScreenTraceTest, SkipsEmptyTilesToHitThinWallAndRejectsBehindThickness)
{
    const auto proj = Mathematics::MakePerspectiveLH_ZO_ReverseZ(kFovY, 1.0f, kNearPlane, kFarPlane);
    const float wallRaw = RawDepthForEyeZ(proj, 12.0f);
    const float occluderRaw = RawDepthForEyeZ(proj, 5.0f);

    // Background = 0.0, thin 1px-wide wall column at x = 48 (z = 12 m),
    // and an occluder column at x = 40 (z = 5 m) on the lower half (y >= 40).
    std::vector<float> mip0(kExtent * kExtent, 0.0f);
    for (uint32_t y = 0u; y < kExtent; ++y)
        mip0[y * kExtent + 48u] = wallRaw;
    for (uint32_t y = 40u; y < kExtent; ++y)
        mip0[y * kExtent + 40u] = occluderRaw;
    const TextureHandle pyramid = CreateDepthPyramid(mip0);

    // Pixel (16, 16) -> ndc.x = (16.5/64)*2 - 1, ndc.y = 1 - (16.5/64)*2.
    // Ray along +X and slightly +Z from (x_at_z10, y_at_z10, 10) toward x_at_z12 at column 48.
    const float tanHalf = std::tan(kFovY * 0.5f);
    const float ndcXStart = (16.5f / kExtent) * 2.0f - 1.0f;
    const float ndcYTop = 1.0f - (16.5f / kExtent) * 2.0f;
    const float ndcXWall = (48.5f / kExtent) * 2.0f - 1.0f;
    const Mathematics::Vector3 originTop{ndcXStart * 10.0f * tanHalf, ndcYTop * 10.0f * tanHalf, 10.0f};
    const Mathematics::Vector3 targetTop{ndcXWall * 12.0f * tanHalf, ndcYTop * 12.0f * tanHalf, 12.0f};
    const Mathematics::Vector3 dirTop = (targetTop - originTop).Normalize();

    // Lower row y = 48 passes behind occluder at x = 40 (z = 5 m, ~5.5 m in front of ray -> > thickness).
    const float ndcYBot = 1.0f - (48.5f / kExtent) * 2.0f;
    const Mathematics::Vector3 originBot{ndcXStart * 10.0f * tanHalf, ndcYBot * 10.0f * tanHalf, 10.0f};
    const Mathematics::Vector3 targetBot{ndcXWall * 12.0f * tanHalf, ndcYBot * 12.0f * tanHalf, 12.0f};
    const Mathematics::Vector3 dirBot = (targetBot - originBot).Normalize();

    // Near-edge wall test at x = 62 (uv.x ~ 0.976, inside 0.08 edge fade) -> partial weight.
    std::vector<float> edgeMip0 = mip0;
    for (uint32_t y = 0u; y < kExtent; ++y)
        edgeMip0[y * kExtent + 62u] = wallRaw;
    const TextureHandle edgePyramid = CreateDepthPyramid(edgeMip0);
    const float ndcXEdge = (62.5f / kExtent) * 2.0f - 1.0f;
    const Mathematics::Vector3 targetEdge{ndcXEdge * 12.0f * tanHalf, ndcYTop * 12.0f * tanHalf, 12.0f};

    const auto results = RunTraces(
        pyramid, proj,
        {
            {originTop, dirTop},                            // 0: hits thin wall at x = 48
            {originBot, dirBot},                            // 1: passes behind x = 40 occluder -> misses
            {originTop, Mathematics::Vector3{-1.f, 0.f, 0.f}}, // 2: exits left edge -> misses
        });
    ASSERT_EQ(results.size(), 3u);
    EXPECT_TRUE(results[0].Hit);
    EXPECT_NEAR(results[0].U, 48.0f / kExtent, 2.0f / kExtent);
    EXPECT_NEAR(results[0].T, (targetTop - originTop).Length(), 0.75f);
    EXPECT_FLOAT_EQ(results[0].Weight, 1.0f);

    EXPECT_FALSE(results[1].Hit) << "ray passing > thickness behind occluder must miss";
    EXPECT_FALSE(results[2].Hit) << "ray exiting viewport must miss";

    const auto edgeResults = RunTraces(
        edgePyramid, proj, {{originTop, (targetEdge - originTop).Normalize()}});
    ASSERT_EQ(edgeResults.size(), 1u);
    EXPECT_TRUE(edgeResults[0].Hit);
    EXPECT_GT(edgeResults[0].Weight, 0.0f);
    EXPECT_LT(edgeResults[0].Weight, 1.0f);
}

} // namespace
