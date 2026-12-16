// GPU tests for the HZB sparse screen-probe Contact GI passes: verifies the shipped kernels fit
// the web/compat storage-buffer budget and produce chromatic indirect bounce from nearby lit
// screen geometry while falling back cleanly to DDGI on misses/sky.
#include <gtest/gtest.h>

#include "DDGIShippedKernel.h"
#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Mathematics/MatrixOps.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Core/NamedPushConstantWriter.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Core/ViewParamsLayout.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "TestDeviceHelper.h"

#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Rendering;

namespace
{

constexpr uint32_t kExtent = 64u;
constexpr uint32_t kMipLevels = 7u;
constexpr uint32_t kProbeTile = 8u;
constexpr uint32_t kProbeRays = 4u;
constexpr uint32_t kGridX = kExtent / kProbeTile;
constexpr uint32_t kGridY = kExtent / kProbeTile;
constexpr uint32_t kProbeCount = kGridX * kGridY;
constexpr uint64_t kProbeBytes = 176ull;

constexpr float kNearPlane = 0.1f;
constexpr float kFarPlane = 500.0f;
constexpr float kFovY = 1.04719755f; // 60 deg

void WriteMatrix(const Mathematics::Matrix4x4& m, float (&out)[16])
{
    for (int col = 0; col < 4; ++col)
    {
        out[col * 4 + 0] = m[col].x;
        out[col * 4 + 1] = m[col].y;
        out[col * 4 + 2] = m[col].z;
        out[col * 4 + 3] = m[col].w;
    }
}

float RawDepthForEyeZ(const Mathematics::Matrix4x4& proj, float eyeZ)
{
    const float clipZ = proj[2].z * eyeZ + proj[3].z;
    const float clipW = proj[2].w * eyeZ + proj[3].w;
    return clipZ / clipW;
}

class ScreenSpaceGIComputeTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        m_Device = CreateVulkanDeviceFast();
        if (!m_Device)
            GTEST_SKIP() << "No Vulkan device available";

        std::string err;
        ASSERT_TRUE(LoadDDGIShippedKernel(*m_Device, "ssgi_probe_trace", m_Trace, err)) << err;
        ASSERT_TRUE(LoadDDGIShippedKernel(*m_Device, "ssgi_probe_project", m_Project, err)) << err;
        ASSERT_TRUE(LoadDDGIShippedKernel(*m_Device, "ssgi_probe_integrate", m_Integrate, err)) << err;

        m_PointSampler = m_Device->CreateSampler(SamplerDesc::PointClamp("SSGITest.Point"));
        m_LinearSampler = m_Device->CreateSampler(SamplerDesc::MaterialLinearClamp("SSGITest.Linear"));
        ASSERT_TRUE(m_PointSampler.IsValid());
        ASSERT_TRUE(m_LinearSampler.IsValid());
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
        if (m_PointSampler.IsValid())
            m_Device->DestroySampler(m_PointSampler);
        if (m_LinearSampler.IsValid())
            m_Device->DestroySampler(m_LinearSampler);
        m_Device->Shutdown();
    }

    BufferHandle MakeBuffer(const void* data, size_t bytes, BufferUsage usage, BufferMemoryUsage memory)
    {
        BufferDesc bd{};
        bd.size = bytes;
        bd.usage = static_cast<uint32_t>(usage);
        bd.memoryUsage = memory;
        const BufferHandle buf = m_Device->CreateBuffer(bd);
        m_Buffers.push_back(buf);
        if (data && memory == BufferMemoryUsage::Upload)
        {
            void* mapped = m_Device->MapBuffer(buf);
            std::memcpy(mapped, data, bytes);
            m_Device->UnmapBuffer(buf);
        }
        return buf;
    }

    TextureHandle MakeTexture(CommandList& cl, uint32_t w, uint32_t h, const std::vector<float>& data,
                              bool rgba16f, bool storageTarget = false)
    {
        TextureDesc td{};
        td.width = w;
        td.height = h;
        td.depth = 1;
        td.mipLevels = 1;
        td.arrayLayers = 1;
        td.sampleCount = 1;
        td.format = static_cast<uint32_t>(rgba16f ? TextureFormat::R16G16B16A16_FLOAT : TextureFormat::R32_FLOAT);
        td.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferDst |
                                          TextureUsage::TransferSrc |
                                          (storageTarget ? TextureUsage::UnorderedAccess : TextureUsage::None));
        const TextureHandle tex = m_Device->CreateTexture(td);
        m_Textures.push_back(tex);

        if (!data.empty())
        {
            const size_t bytes = data.size() * (rgba16f ? sizeof(uint16_t) : sizeof(float));
            const BufferHandle staging = MakeBuffer(nullptr, bytes, BufferUsage::TransferSrc, BufferMemoryUsage::Upload);
            void* mapped = m_Device->MapBuffer(staging);
            if (rgba16f)
            {
                auto* dst = static_cast<uint16_t*>(mapped);
                for (size_t i = 0; i < data.size(); ++i)
                    dst[i] = glm::packHalf1x16(data[i]);
            }
            else
            {
                std::memcpy(mapped, data.data(), bytes);
            }
            m_Device->UnmapBuffer(staging);
            cl.Barrier(ResourceBarrier::CreateTextureBarrier(tex, ResourceState::Undefined, ResourceState::CopyDest));
            cl.CopyBufferToTextureSubresource(staging, tex, 0, 0, w, h);
            cl.Barrier(ResourceBarrier::CreateTextureBarrier(
                tex, ResourceState::CopyDest,
                storageTarget ? ResourceState::UnorderedAccess : ResourceState::ShaderResource));
        }
        else
        {
            cl.Barrier(ResourceBarrier::CreateTextureBarrier(
                tex, ResourceState::Undefined,
                storageTarget ? ResourceState::UnorderedAccess : ResourceState::ShaderResource));
        }
        return tex;
    }

    TextureHandle MakeMaxDepthPyramid(CommandList& cl, const std::vector<float>& mip0)
    {
        TextureDesc td{};
        td.width = kExtent;
        td.height = kExtent;
        td.depth = 1;
        td.mipLevels = kMipLevels;
        td.arrayLayers = 1;
        td.sampleCount = 1;
        td.format = static_cast<uint32_t>(TextureFormat::R32_FLOAT);
        td.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
        const TextureHandle tex = m_Device->CreateTexture(td);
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
                    mips[mip][y * w + x] = std::max(std::max(a, b), std::max(c, d));
                }
            }
        }

        cl.Barrier(ResourceBarrier::CreateTextureBarrier(tex, ResourceState::Undefined, ResourceState::CopyDest));
        for (uint32_t mip = 0u; mip < kMipLevels; ++mip)
        {
            const uint32_t w = kExtent >> mip;
            const size_t bytes = mips[mip].size() * sizeof(float);
            const BufferHandle staging = MakeBuffer(mips[mip].data(), bytes, BufferUsage::TransferSrc,
                                                    BufferMemoryUsage::Upload);
            cl.CopyBufferToTextureSubresource(staging, tex, mip, 0, w, w);
        }
        cl.Barrier(ResourceBarrier::CreateTextureBarrier(tex, ResourceState::CopyDest, ResourceState::ShaderResource));
        return tex;
    }

    std::unique_ptr<IDevice> m_Device;
    DDGIShippedKernel m_Trace;
    DDGIShippedKernel m_Project;
    DDGIShippedKernel m_Integrate;
    SamplerHandle m_PointSampler;
    SamplerHandle m_LinearSampler;
    std::vector<TextureHandle> m_Textures;
    std::vector<BufferHandle> m_Buffers;
};

TEST(ScreenSpaceGIShaderBudget, ShadersLoadAndFitWebGpuStorageBufferBudget)
{
    struct Budget
    {
        const char* Kernel;
        uint32_t ExpectedStorageBuffers;
    };
    constexpr std::array<Budget, 3> kBudgets{{
        {"ssgi_probe_trace", 1u},
        {"ssgi_probe_project", 2u},
        {"ssgi_probe_integrate", 1u},
    }};
    for (const Budget& b : kBudgets)
    {
        SCOPED_TRACE(b.Kernel);
        ShaderPackage pkg{};
        std::string err;
        ASSERT_TRUE(LoadShaderPkg(std::string("Shaders/") + b.Kernel + ".shaderpkg", ShaderSourceKind::SpirV,
                                  pkg, &err))
            << err;
        uint32_t ssboCount = 0u;
        for (const auto& set : pkg.meta.Sets)
            for (const auto& binding : set.Bindings)
                if (binding.Type == ShaderMetaBindingType::kStorageBuffer)
                    ++ssboCount;
        EXPECT_LE(ssboCount, 7u);
        EXPECT_EQ(ssboCount, b.ExpectedStorageBuffers);
    }
}

TEST_F(ScreenSpaceGIComputeTest, ContactBounceFromBrightWallColorsAdjacentFloorAndFallsBackToDdgiOnMiss)
{
    using GameEngine::Engine::Renderer::Pipeline::Nodes::Detail::BindStorageImageByName;

    const Mathematics::Matrix4x4 proj =
        Mathematics::MakePerspectiveLH_ZO_ReverseZ(kFovY, 1.0f, kNearPlane, kFarPlane);
    const Mathematics::Matrix4x4 invProj = Mathematics::Inverse(proj);
    const Mathematics::Matrix4x4 identity = Mathematics::Matrix4x4::Identity();

    ViewParamsUBO vp{};
    WriteMatrix(invProj, vp.ge_invProj);
    WriteMatrix(identity, vp.ge_viewRel);
    vp.ge_depthTerms[0] = proj[2].z;
    vp.ge_depthTerms[1] = proj[3].z;
    vp.ge_depthTerms[2] = proj[2].w;
    vp.ge_depthTerms[3] = proj[3].w;
    vp.ge_viewRanges[0] = kNearPlane;
    vp.ge_viewRanges[1] = kFarPlane;
    vp.ge_screenSize[0] = static_cast<float>(kExtent);
    vp.ge_screenSize[1] = static_cast<float>(kExtent);
    vp.ge_screenSize[2] = 1.0f / static_cast<float>(kExtent);
    vp.ge_screenSize[3] = 1.0f / static_cast<float>(kExtent);
    WriteMatrix(proj, vp.ge_proj);
    WriteMatrix(identity, vp.ge_invViewRel);
    WriteMatrix(proj, vp.ge_prevViewProjRel);

    constexpr float kNeutralDdgi = 0.6f;
    const float tanHalf = std::tan(kFovY * 0.5f);
    constexpr float kWallX = -0.35f;
    constexpr float kFloorY = -0.80f;
    constexpr float kMinZ = 1.6f;
    constexpr float kMaxZ = 6.0f;

    std::vector<float> depthData(kExtent * kExtent, 0.0f);
    std::vector<float> prevSceneData(kExtent * kExtent * 4u, 0.0f);
    std::vector<float> ddgiIrrData(kExtent * kExtent * 4u, 0.0f);
    std::vector<float> ddgiNormData(kExtent * kExtent * 4u, 0.0f);

    // Analytic 3D corner (+Z forward, +Y up, +X right): bright red vertical wall on the left
    // meeting a neutral floor below, with empty sky to the upper-right.
    for (uint32_t y = 0u; y < kExtent; ++y)
    {
        for (uint32_t x = 0u; x < kExtent; ++x)
        {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(kExtent);
            const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(kExtent);
            const float ndcX = u * 2.0f - 1.0f;
            const float ndcY = 1.0f - v * 2.0f;
            const float dx = ndcX * tanHalf;
            const float dy = ndcY * tanHalf;

            float bestZ = 1e9f;
            int hitSurface = 0; // 0 = sky, 1 = wall, 2 = floor

            if (dx < -1e-5f)
            {
                const float zWall = kWallX / dx;
                const float hy = zWall * dy;
                if (zWall >= kMinZ && zWall <= kMaxZ && hy >= kFloorY && hy <= 1.6f && zWall < bestZ)
                {
                    bestZ = zWall;
                    hitSurface = 1;
                }
            }
            if (dy < -1e-5f)
            {
                const float zFloor = kFloorY / dy;
                const float hx = zFloor * dx;
                if (zFloor >= kMinZ && zFloor <= kMaxZ && hx >= kWallX && hx <= 1.2f && zFloor < bestZ)
                {
                    bestZ = zFloor;
                    hitSurface = 2;
                }
            }

            if (hitSurface == 0)
                continue;

            const size_t idx = static_cast<size_t>(y) * kExtent + x;
            const float d = RawDepthForEyeZ(proj, bestZ);
            depthData[idx] = d;

            ddgiIrrData[idx * 4u + 0] = kNeutralDdgi;
            ddgiIrrData[idx * 4u + 1] = kNeutralDdgi;
            ddgiIrrData[idx * 4u + 2] = kNeutralDdgi;
            ddgiIrrData[idx * 4u + 3] = d;

            if (hitSurface == 1)
            {
                prevSceneData[idx * 4u + 0] = 20.0f;
                prevSceneData[idx * 4u + 1] = 0.2f;
                prevSceneData[idx * 4u + 2] = 0.2f;
                prevSceneData[idx * 4u + 3] = 1.0f;

                ddgiNormData[idx * 4u + 0] = 1.0f;
                ddgiNormData[idx * 4u + 1] = 0.0f;
                ddgiNormData[idx * 4u + 2] = 0.0f;
            }
            else
            {
                prevSceneData[idx * 4u + 0] = 0.2f;
                prevSceneData[idx * 4u + 1] = 0.2f;
                prevSceneData[idx * 4u + 2] = 0.2f;
                prevSceneData[idx * 4u + 3] = 1.0f;

                ddgiNormData[idx * 4u + 0] = 0.0f;
                ddgiNormData[idx * 4u + 1] = 1.0f;
                ddgiNormData[idx * 4u + 2] = 0.0f;
            }
        }
    }

    const std::array<uint32_t, 4> exposureData{
        0x3f800000u, // exposureScale = 1.0f
        1u,          // valid = 1
        0x3f800000u, // preExposure = 1.0f
        0x3f800000u, // previousPreExposure = 1.0f
    };

    const BufferHandle vpBuf = MakeBuffer(&vp, sizeof(vp), BufferUsage::Uniform, BufferMemoryUsage::Upload);
    const BufferHandle expBuf = MakeBuffer(exposureData.data(), sizeof(exposureData),
                                           BufferUsage::Storage, BufferMemoryUsage::Upload);
    const BufferHandle probesA = MakeBuffer(nullptr, kProbeCount * kProbeBytes,
                                            BufferUsage::Storage, BufferMemoryUsage::DeviceLocal);
    const BufferHandle probesB = MakeBuffer(nullptr, kProbeCount * kProbeBytes,
                                            BufferUsage::Storage, BufferMemoryUsage::DeviceLocal);

    auto cl = m_Device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    const TextureHandle depthTex = MakeTexture(*cl, kExtent, kExtent, depthData, false, false);
    const TextureHandle hzbTex = MakeMaxDepthPyramid(*cl, depthData);
    const TextureHandle ddgiIrrTex = MakeTexture(*cl, kExtent, kExtent, ddgiIrrData, true, false);
    const TextureHandle ddgiNormTex = MakeTexture(*cl, kExtent, kExtent, ddgiNormData, true, false);
    const TextureHandle prevSceneTex = MakeTexture(*cl, kExtent, kExtent, prevSceneData, true, false);
    const TextureHandle tracedRaysTex = MakeTexture(*cl, kGridX * kProbeRays, kGridY * kProbeRays, {}, true, true);
    const TextureHandle combinedTex = MakeTexture(*cl, kExtent, kExtent, {}, true, true);

    // 1. ssgi_probe_trace
    {
        DescriptorSetDesc dsd{};
        dsd.layout = m_Trace.Layout;
        dsd.transient = true;
        const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsd);
        NamedDescriptorWriter wd(m_Device.get(), ds, m_Trace.Meta, 0);
        wd.AddCombinedImageSampler("uViewDepth", depthTex, m_PointSampler);
        wd.AddCombinedImageSampler("uDepthPyramid", hzbTex, m_PointSampler);
        wd.AddCombinedImageSampler("uResolveIrradiance", ddgiIrrTex, m_PointSampler);
        wd.AddCombinedImageSampler("uResolveNormal", ddgiNormTex, m_PointSampler);
        wd.AddCombinedImageSampler("uPrevSceneColor", prevSceneTex, m_LinearSampler);
        wd.AddCombinedImageSampler("uPrevIrradiance", ddgiIrrTex, m_PointSampler);
        wd.AddStorageBuffer("uExposure", expBuf, 0, sizeof(exposureData));
        wd.AddUniformBuffer("ViewParams", vpBuf, 0, sizeof(vp));
        wd.Flush();
        BindStorageImageByName(m_Device.get(), ds, m_Trace.Meta, "uTracedRays", tracedRaysTex);

        cl->SetPipeline(m_Trace.Pipeline);
        cl->BindDescriptorSet(0, ds, m_Trace.Pipeline);
        struct TracePC
        {
            uint32_t frameIndex = 0u;
            uint32_t prevSceneValid = 1u;
            float maxDistance = 4.0f;
            float thickness = 0.5f;
            std::array<float, 4> viewportRect{0.0f, 0.0f, 1.0f, 1.0f};
        } pc{};
        cl->SetPushConstants(pc);
        cl->Dispatch((kGridX * kProbeRays + 7u) / 8u, (kGridY * kProbeRays + 7u) / 8u, 1u);
        cl->Barrier(ResourceBarrier::CreateTextureBarrier(
            tracedRaysTex, ResourceState::UnorderedAccess, ResourceState::ShaderResource));
    }

    // 2..4. ssgi_probe_project (project + filter step 1 + filter step 2)
    auto dispatchProject = [&](uint32_t mode, int32_t stepTiles, BufferHandle inBuf, BufferHandle outBuf)
    {
        DescriptorSetDesc dsd{};
        dsd.layout = m_Project.Layout;
        dsd.transient = true;
        const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsd);
        NamedDescriptorWriter wd(m_Device.get(), ds, m_Project.Meta, 0);
        wd.AddCombinedImageSampler("uResolveIrradiance", ddgiIrrTex, m_PointSampler);
        wd.AddCombinedImageSampler("uResolveNormal", ddgiNormTex, m_PointSampler);
        wd.AddCombinedImageSampler("uTracedRays", tracedRaysTex, m_PointSampler);
        wd.AddStorageBuffer("SsgiProbesIn", inBuf, 0, kProbeCount * kProbeBytes);
        wd.AddStorageBuffer("SsgiProbesOut", outBuf, 0, kProbeCount * kProbeBytes);
        wd.AddUniformBuffer("ViewParams", vpBuf, 0, sizeof(vp));
        wd.Flush();

        cl->SetPipeline(m_Project.Pipeline);
        cl->BindDescriptorSet(0, ds, m_Project.Pipeline);
        struct ProjectPC
        {
            uint32_t frameIndex = 0u;
            uint32_t mode = 0u;
            int32_t stepTiles = 1;
            uint32_t pad = 0u;
        } pc{0u, mode, stepTiles, 0u};
        cl->SetPushConstants(pc);
        cl->Dispatch((kGridX + 7u) / 8u, (kGridY + 7u) / 8u, 1u);
        cl->Barrier(ResourceBarrier::CreateBufferBarrier(
            outBuf, ResourceState::UnorderedAccess, ResourceState::ShaderResource));
    };
    dispatchProject(0u, 1, probesB, probesA);
    dispatchProject(1u, 1, probesA, probesB);
    dispatchProject(1u, 2, probesB, probesA);

    // 5. ssgi_probe_integrate
    {
        DescriptorSetDesc dsd{};
        dsd.layout = m_Integrate.Layout;
        dsd.transient = true;
        const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsd);
        NamedDescriptorWriter wd(m_Device.get(), ds, m_Integrate.Meta, 0);
        wd.AddCombinedImageSampler("uViewDepth", depthTex, m_PointSampler);
        wd.AddCombinedImageSampler("uResolveIrradiance", ddgiIrrTex, m_PointSampler);
        wd.AddCombinedImageSampler("uResolveNormal", ddgiNormTex, m_PointSampler);
        wd.AddStorageBuffer("SsgiProbesIn", probesA, 0, kProbeCount * kProbeBytes);
        wd.AddUniformBuffer("ViewParams", vpBuf, 0, sizeof(vp));
        wd.Flush();
        BindStorageImageByName(m_Device.get(), ds, m_Integrate.Meta, "uCombinedIrradiance", combinedTex);

        cl->SetPipeline(m_Integrate.Pipeline);
        cl->BindDescriptorSet(0, ds, m_Integrate.Pipeline);
        struct IntegratePC
        {
            uint32_t frameIndex = 0u;
            float intensity = 1.0f;
            uint32_t pad0 = 0u;
            uint32_t pad1 = 0u;
        } pc{};
        cl->SetPushConstants(pc);
        cl->Dispatch((kExtent + 7u) / 8u, (kExtent + 7u) / 8u, 1u);
    }

    const BufferHandle readback = m_Device->CreateReadbackBuffer(kExtent * kExtent * 4u * sizeof(uint16_t));
    m_Buffers.push_back(readback);
    cl->Barrier(ResourceBarrier::CreateTextureBarrier(
        combinedTex, ResourceState::UnorderedAccess, ResourceState::CopySource));
    cl->CopyTextureSubresourceToBuffer(combinedTex, 0, 0, readback, kExtent, kExtent);
    cl->End();

    std::vector<CommandList*> lists{cl.get()};
    m_Device->ExecuteCommandLists(lists);
    m_Device->WaitForIdle();

    const auto* halves = static_cast<const uint16_t*>(m_Device->MapBuffer(readback));
    ASSERT_NE(halves, nullptr);
    auto readPixel = [&](uint32_t x, uint32_t y) -> std::array<float, 4>
    {
        const size_t base = (static_cast<size_t>(y) * kExtent + x) * 4u;
        return {
            glm::unpackHalf1x16(halves[base + 0]),
            glm::unpackHalf1x16(halves[base + 1]),
            glm::unpackHalf1x16(halves[base + 2]),
            glm::unpackHalf1x16(halves[base + 3]),
        };
    };

    for (uint32_t y = 0u; y < kExtent; ++y)
    {
        for (uint32_t x = 0u; x < kExtent; ++x)
        {
            const auto px = readPixel(x, y);
            for (int c = 0; c < 4; ++c)
                ASSERT_TRUE(std::isfinite(px[c])) << "non-finite at (" << x << ", " << y << ")";
        }
    }

    // Floor texels adjacent to the bright red left wall receive strong red contact bounce.
    ASSERT_GT(depthData[48u * kExtent + 28u], 0.0f);
    const auto nearWall = readPixel(28u, 48u);
    EXPECT_GT(nearWall[0], nearWall[1] * 1.4f);
    EXPECT_GT(nearWall[0], nearWall[2] * 1.4f);
    EXPECT_GT(nearWall[0], kNeutralDdgi);

    // Floor texels near the right sky edge miss the wall and preserve the DDGI fallback without blackening.
    ASSERT_GT(depthData[48u * kExtent + 52u], 0.0f);
    const auto farEdge = readPixel(52u, 48u);
    EXPECT_GT(farEdge[1], 0.35f);
    EXPECT_GT(farEdge[2], 0.35f);

    // Sky texels remain zero.
    ASSERT_FLOAT_EQ(depthData[12u * kExtent + 52u], 0.0f);
    const auto sky = readPixel(52u, 12u);
    EXPECT_FLOAT_EQ(sky[0], 0.0f);
    EXPECT_FLOAT_EQ(sky[1], 0.0f);
    EXPECT_FLOAT_EQ(sky[2], 0.0f);
    EXPECT_FLOAT_EQ(sky[3], 0.0f);

    m_Device->UnmapBuffer(readback);
}

} // namespace
