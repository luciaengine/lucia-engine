// Variable Rate Shading (VRS) and Metal RasterizationRateMap tests: verifies capability reporting,
// Khronos fragment shading-rate encoding, foveated rate-map physical size reduction, parameter data
// copy, and Metal 3 / Metal 4 render-pass attachment.

#include <gtest/gtest.h>

#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/VariableRateShading.h"

#include "MetalShippedTestSupport.h"
#include "ScopedEnvVar.h"

#include <cstring>
#include <memory>
#include <vector>

namespace GameEngine::Rendering::Tests
{

TEST(MetalVrs, EncodeFragmentShadingRateMatchesKhronosSpec)
{
    EXPECT_EQ(EncodeFragmentShadingRate(ShadingRate::Rate1x1), 0x0u);
    EXPECT_EQ(EncodeFragmentShadingRate(ShadingRate::Rate1x2), 0x1u);
    EXPECT_EQ(EncodeFragmentShadingRate(ShadingRate::Rate2x1), 0x4u);
    EXPECT_EQ(EncodeFragmentShadingRate(ShadingRate::Rate2x2), 0x5u);
    EXPECT_EQ(EncodeFragmentShadingRate(ShadingRate::Rate2x4), 0x6u);
    EXPECT_EQ(EncodeFragmentShadingRate(ShadingRate::Rate4x2), 0x9u);
    EXPECT_EQ(EncodeFragmentShadingRate(ShadingRate::Rate4x4), 0xAu);
}

TEST(MetalVrs, CapabilitiesReportRasterizationRateMap)
{
    for (const bool disableMetal4 : {false, true})
    {
        const ScopedEnvVar metalMode("GE_METAL_DISABLE_METAL4", disableMetal4 ? "1" : "0");
        auto device = CreateMetalDevice();
        if (!device)
            GTEST_SKIP() << "Metal backend unavailable";

        const auto& caps = device->GetCapabilities();
        EXPECT_TRUE(caps.supportsRasterizationRateMap) << "disableMetal4=" << disableMetal4;
        EXPECT_TRUE(caps.supportsVariableRateShading) << "disableMetal4=" << disableMetal4;
        device->Shutdown();
    }
}

TEST(MetalVrs, FoveatedRateMapShrinksPhysicalTargetAndRendersOnMetal4AndMetal3)
{
    for (const bool disableMetal4 : {false, true})
    {
        const ScopedEnvVar metalMode("GE_METAL_DISABLE_METAL4", disableMetal4 ? "1" : "0");
        auto device = CreateMetalDevice();
        if (!device)
            GTEST_SKIP() << "Metal backend unavailable";
        if (!device->GetCapabilities().supportsRasterizationRateMap)
            GTEST_SKIP() << "RasterizationRateMap unsupported on this GPU";

        constexpr uint32_t kScreenSize = 256;
        const RasterizationRateMapDesc mapDesc =
            RasterizationRateMapDesc::CreateFoveated(kScreenSize, kScreenSize, 16u, 0.35f, 0.5f);
        std::unique_ptr<IRasterizationRateMap> rateMap = device->CreateRasterizationRateMap(mapDesc);
        ASSERT_NE(rateMap, nullptr) << "disableMetal4=" << disableMetal4;
        EXPECT_EQ(rateMap->ScreenWidth(), kScreenSize);
        EXPECT_EQ(rateMap->ScreenHeight(), kScreenSize);
        EXPECT_LT(rateMap->PhysicalWidth(), kScreenSize);
        EXPECT_LT(rateMap->PhysicalHeight(), kScreenSize);
        EXPECT_GT(rateMap->ParameterDataSizeBytes(), 0u);

        BufferDesc paramDesc{};
        paramDesc.size = rateMap->ParameterDataSizeBytes();
        paramDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::Uniform);
        paramDesc.memoryUsage = BufferMemoryUsage::Upload;
        paramDesc.debugName = "VRS.ParamBuffer";
        const BufferHandle paramBuf = device->CreateBuffer(paramDesc);
        ASSERT_TRUE(paramBuf.IsValid());
        EXPECT_TRUE(rateMap->CopyParameterData(paramBuf, 0u));

        const uint32_t physW = rateMap->PhysicalWidth();
        const uint32_t physH = rateMap->PhysicalHeight();
        TextureDesc texDesc{};
        texDesc.width = physW;
        texDesc.height = physH;
        texDesc.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
        texDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource |
                                              TextureUsage::TransferSrc);
        texDesc.debugName = "VRS.PhysicalColor";
        const TextureHandle color = device->CreateTexture(texDesc);
        ASSERT_TRUE(color.IsValid());

        auto list = device->CreateCommandList(IDevice::QueueType::Graphics);
        list->Begin();
        RenderPassDesc pass{};
        pass.colorTargetCount = 1;
        pass.colorTargets[0] = color;
        pass.clearColor[0] = true;
        pass.clearColorValue[0] = ColorLinear(0.25f, 0.75f, 0.5f, 1.0f);
        pass.rasterizationRateMap = rateMap.get();
        list->BeginRenderPass(pass);
        list->EndRenderPass();
        list->End();
        device->ExecuteCommandLists({list.get()});
        device->WaitForIdle();

        const size_t readBytes = static_cast<size_t>(physW) * physH * 4u;
        const BufferHandle readback = device->CreateReadbackBuffer(readBytes, "VRS.Readback");
        auto copyList = device->CreateCommandList(IDevice::QueueType::Graphics);
        copyList->Begin();
        copyList->CopyTextureToBuffer(color, readback, physW, physH);
        copyList->End();
        device->ExecuteCommandLists({copyList.get()});
        device->WaitForIdle();

        std::vector<uint8_t> pixels(readBytes, 0u);
        const auto* mapped = static_cast<const uint8_t*>(device->MapBuffer(readback));
        ASSERT_NE(mapped, nullptr);
        std::memcpy(pixels.data(), mapped, readBytes);
        device->UnmapBuffer(readback);
        EXPECT_NEAR(pixels[0], 64u, 2u);
        EXPECT_NEAR(pixels[1], 191u, 2u);
        EXPECT_NEAR(pixels[2], 128u, 2u);

        device->DestroyBuffer(readback);
        device->DestroyTexture(color);
        device->DestroyBuffer(paramBuf);
        device->Shutdown();
    }
}

TEST(MetalVrs, RasterizationRateMapScreenToPhysicalLutIsMonotonicAndWithinPhysicalBounds)
{
    constexpr uint32_t kScreenW = 512u;
    constexpr uint32_t kScreenH = 320u;
    const RasterizationRateMapDesc mapDesc =
        RasterizationRateMapDesc::CreateFoveated(kScreenW, kScreenH, 16u, 0.45f, 0.5f);

    std::vector<float> analyticalX;
    std::vector<float> analyticalY;
    ASSERT_TRUE(mapDesc.BuildScreenToPhysicalLut(analyticalX, analyticalY));
    ASSERT_EQ(analyticalX.size(), kScreenW);
    ASSERT_EQ(analyticalY.size(), kScreenH);
    for (uint32_t i = 1u; i < kScreenW; ++i)
        EXPECT_GT(analyticalX[i], analyticalX[i - 1u]);
    for (uint32_t i = 1u; i < kScreenH; ++i)
        EXPECT_GT(analyticalY[i], analyticalY[i - 1u]);

    for (const bool disableMetal4 : {false, true})
    {
        const ScopedEnvVar metalMode("GE_METAL_DISABLE_METAL4", disableMetal4 ? "1" : "0");
        auto device = CreateMetalDevice();
        if (!device)
            GTEST_SKIP() << "Metal backend unavailable";
        if (!device->GetCapabilities().supportsRasterizationRateMap)
            GTEST_SKIP() << "RasterizationRateMap unsupported on this GPU";

        std::unique_ptr<IRasterizationRateMap> rateMap = device->CreateRasterizationRateMap(mapDesc);
        ASSERT_NE(rateMap, nullptr);

        std::vector<float> lutX;
        std::vector<float> lutY;
        ASSERT_TRUE(rateMap->BuildScreenToPhysicalLut(lutX, lutY));
        ASSERT_EQ(lutX.size(), kScreenW);
        ASSERT_EQ(lutY.size(), kScreenH);

        const float physW = static_cast<float>(rateMap->PhysicalWidth());
        const float physH = static_cast<float>(rateMap->PhysicalHeight());
        EXPECT_GE(lutX.front(), 0.0f);
        EXPECT_LE(lutX.back(), physW);
        EXPECT_GT(lutX.back(), physW * 0.90f);
        EXPECT_GE(lutY.front(), 0.0f);
        EXPECT_LE(lutY.back(), physH);
        EXPECT_GT(lutY.back(), physH * 0.90f);
        for (uint32_t x = 1u; x < kScreenW; ++x)
            EXPECT_GE(lutX[x], lutX[x - 1u]);
        for (uint32_t y = 1u; y < kScreenH; ++y)
            EXPECT_GE(lutY[y], lutY[y - 1u]);

        device->Shutdown();
    }
}

} // namespace GameEngine::Rendering::Tests
