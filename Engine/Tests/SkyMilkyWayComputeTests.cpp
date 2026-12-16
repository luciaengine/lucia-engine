// GPU tests for the Milky Way equirectangular compute bake (sky_milky_way_bake.shaderpkg)
// and SkyRenderer's Milky Way texture/descriptor integration.
#include <gtest/gtest.h>

#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Materials/Shader/ShaderMeta.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "Rendering/Sky/SkyRenderer.h"
#include "TestDeviceHelper.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Rendering;

namespace
{

constexpr uint32_t kWidth = 256u;
constexpr uint32_t kHeight = 128u;
constexpr float kPi = 3.14159265359f;
constexpr float kTau = 6.28318530718f;
constexpr float kMilkyWayRange = 4.0f;

std::pair<uint32_t, uint32_t> CelestialDirToTexel(float cx, float cy, float cz)
{
    const float safeX = (std::abs(cx) + std::abs(cy) > 1e-6f) ? cx : 1e-6f;
    float u = std::atan2(cy, safeX) / kTau + 0.5f;
    float v = std::acos(std::clamp(cz, -1.0f, 1.0f)) / kPi;
    u = std::clamp(u, 0.0f, 0.9999f);
    v = std::clamp(v, 0.0f, 0.9999f);
    return {
        std::min(kWidth - 1u, static_cast<uint32_t>(u * static_cast<float>(kWidth))),
        std::min(kHeight - 1u, static_cast<uint32_t>(v * static_cast<float>(kHeight)))
    };
}

class SkyMilkyWayComputeTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        m_Device = CreateVulkanDeviceFast();
        if (!m_Device)
            GTEST_SKIP() << "No Vulkan device available";
    }

    std::unique_ptr<IDevice> m_Device;
};

TEST_F(SkyMilkyWayComputeTest, ComputeBakePlacesBrightGalacticCentreAndDarkPole)
{
    ShaderPackage package{};
    std::string err;
    ASSERT_TRUE(LoadShaderPkg("Shaders/sky_milky_way_bake.shaderpkg", m_Device->PreferredShaderSource(),
                              package, &err))
        << err;
    const auto itCs = package.stageBytes.find("cs");
    ASSERT_NE(itCs, package.stageBytes.end());
    ASSERT_FALSE(itCs->second.empty());

    DescriptorSetLayoutDesc dsdLayout{};
    dsdLayout.bindings = {
        {0u, DescriptorType::StorageImage, 1u, kShaderStageCompute}
    };
    dsdLayout.bindings[0].storageTexelFormat = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    dsdLayout.debugName = "MilkyWayTestLayout";

    PipelineDesc pipeDesc{};
    pipeDesc.type = PipelineType::Compute;
    pipeDesc.computeShader = itCs->second;
    pipeDesc.descriptorSetLayouts.push_back(dsdLayout);
    pipeDesc.debugName = "MilkyWayBakeTest";
    const PipelineHandle pipeline = m_Device->CreatePipeline(pipeDesc);
    ASSERT_TRUE(pipeline.IsValid());

    TextureDesc td{};
    td.width = kWidth;
    td.height = kHeight;
    td.mipLevels = 1;
    td.arrayLayers = 1;
    td.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    td.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource |
                                      TextureUsage::TransferSrc);
    td.debugName = "MilkyWayBakeTestOut";
    const TextureHandle outTex = m_Device->CreateTexture(td);
    ASSERT_TRUE(outTex.IsValid());

    const BufferHandle readback = m_Device->CreateReadbackBuffer(static_cast<uint64_t>(kWidth) * kHeight * 4ull);
    ASSERT_TRUE(readback.IsValid());

    DescriptorSetDesc dsd{};
    dsd.layout = dsdLayout;
    dsd.transient = true;
    const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsd);
    m_Device->UpdateStorageImageBinding(ds, 0u, outTex);

    auto cl = m_Device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    cl->Barrier(ResourceBarrier::CreateTextureBarrier(outTex, ResourceState::Undefined, ResourceState::UnorderedAccess));
    cl->SetPipeline(pipeline);
    cl->BindDescriptorSet(0u, ds, pipeline);
    cl->Dispatch((kWidth + 7u) / 8u, (kHeight + 7u) / 8u, 1u);
    cl->Barrier(ResourceBarrier::CreateTextureBarrier(outTex, ResourceState::UnorderedAccess, ResourceState::CopySource));
    cl->CopyTextureSubresourceToBuffer(outTex, 0u, 0u, readback, kWidth, kHeight);
    cl->End();
    m_Device->ExecuteCommandLists({cl.get()});
    m_Device->WaitForIdle();

    const auto* pixels = static_cast<const uint8_t*>(m_Device->MapBuffer(readback));
    ASSERT_NE(pixels, nullptr);

    auto decodeLum = [&](uint32_t x, uint32_t y) -> float
    {
        const size_t i = (static_cast<size_t>(y) * kWidth + x) * 4u;
        const float r = static_cast<float>(pixels[i + 0]) / 255.0f;
        const float g = static_cast<float>(pixels[i + 1]) / 255.0f;
        const float b = static_cast<float>(pixels[i + 2]) / 255.0f;
        const float dr = r * r * kMilkyWayRange;
        const float dg = g * g * kMilkyWayRange;
        const float db = b * b * kMilkyWayRange;
        return 0.2126f * dr + 0.7152f * dg + 0.0722f * db;
    };

    const auto [cx, cy] = CelestialDirToTexel(-0.0548756f, -0.8734371f, -0.4838350f); // GE_GALACTIC_CENTRE
    const auto [px, py] = CelestialDirToTexel(-0.8676661f, -0.1980764f,  0.4559838f); // GE_GALACTIC_POLE
    const auto [lx, ly] = CelestialDirToTexel( 0.4941094f, -0.4448296f,  0.7469822f); // GE_GALACTIC_90

    const float centreLum = decodeLum(cx, cy);
    const float plane90Lum = decodeLum(lx, ly);
    const float poleLum = decodeLum(px, py);

    // Great Rift dust sits along latitude ~ 0 near longitude ~ 0, while the galactic bulge peaks
    // immediately above/below the dust lane within a few texels of Galactic Centre.
    float bulgePeakLum = 0.0f;
    for (int dy = -6; dy <= 6; ++dy)
    {
        for (int dx = -6; dx <= 6; ++dx)
        {
            const uint32_t sx = static_cast<uint32_t>(std::clamp<int>(static_cast<int>(cx) + dx, 0, kWidth - 1));
            const uint32_t sy = static_cast<uint32_t>(std::clamp<int>(static_cast<int>(cy) + dy, 0, kHeight - 1));
            bulgePeakLum = std::max(bulgePeakLum, decodeLum(sx, sy));
        }
    }

    EXPECT_GT(centreLum, plane90Lum);
    EXPECT_GT(centreLum, 0.1f);
    EXPECT_GT(bulgePeakLum, 0.3f);
    EXPECT_GT(bulgePeakLum, centreLum * 1.25f); // Great Rift dust lane attenuates the equatorial centre
    EXPECT_LT(poleLum, 0.02f);

    m_Device->UnmapBuffer(readback);
    m_Device->DestroyBuffer(readback);
    m_Device->DestroyTexture(outTex);
    m_Device->DestroyPipeline(pipeline);
}

TEST_F(SkyMilkyWayComputeTest, SkyRendererBakesMilkyWayTextureAndBuildsSkyRenderPipeline)
{
    {
        SkyRenderer renderer;
        ASSERT_TRUE(renderer.Initialize(m_Device.get(), SkyRenderer::Config{}));
        EXPECT_EQ(renderer.GetBindingSlots().SkyRender.MilkyWay, 10u);
        EXPECT_TRUE(renderer.EnsureMilkyWayTexture().IsValid());
        EXPECT_TRUE(renderer.EnsureSkyRenderId(*m_Device, false).IsValid());
    }
    m_Device->WaitForIdle();
}

} // namespace
