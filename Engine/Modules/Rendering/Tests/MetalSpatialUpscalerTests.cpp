// The MetalFX spatial upscaler behind IDevice::CreateSpatialUpscaler: it runs on both Metal 3
// and Metal 4 paths, respects GE_METAL_DISABLE_METALFX, and upscales smooth HDR content accurately.

#include <gtest/gtest.h>

#include "Mathematics/HalfFloat.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/SpatialUpscaler.h"
#include "Rendering/Core/TemporalUpscaler.h"

#include "MetalShippedTestSupport.h"
#include "ScopedEnvVar.h"

#include <cmath>
#include <cstring>
#include <memory>
#include <numbers>
#include <vector>

namespace GameEngine::Rendering::Tests
{
namespace
{

constexpr uint32_t kInputSize = 32;
constexpr uint32_t kOutputSize = 64;
constexpr float kHdrScale = 4.0f;

float SpatialPattern(float x, float y)
{
    constexpr float kPeriod = 4.0f;
    const float phase = 2.0f * std::numbers::pi_v<float> / kPeriod;
    return 0.5f + 0.25f * std::sin(phase * x) + 0.25f * std::sin(phase * 0.7f * y + 0.5f);
}

TextureHandle CreateTexture(IDevice& device, uint32_t size, TextureFormat format, TextureUsage usage)
{
    TextureDesc desc{};
    desc.width = size;
    desc.height = size;
    desc.format = static_cast<uint32_t>(format);
    desc.usage = static_cast<uint32_t>(usage | TextureUsage::TransferSrc | TextureUsage::TransferDst);
    return device.CreateTexture(desc);
}

void UploadHalf4(IDevice& device, TextureHandle texture, uint32_t size, const std::vector<uint16_t>& halfValues)
{
    BufferDesc desc{};
    desc.size = halfValues.size() * sizeof(uint16_t);
    desc.usage = static_cast<uint32_t>(BufferUsage::TransferSrc);
    const BufferHandle staging = device.CreateBuffer(desc);
    device.UpdateBuffer(staging, 0, desc.size, halfValues.data());
    auto list = device.CreateCommandList(IDevice::QueueType::Graphics);
    list->Begin();
    list->CopyBufferToTextureSubresource(staging, texture, 0, 0, size, size, 0, 0, 1, 0);
    list->End();
    device.ExecuteCommandLists({list.get()});
    device.WaitForIdle();
    device.DestroyBuffer(staging);
}

std::vector<uint16_t> ReadbackHalf4(IDevice& device, TextureHandle texture, uint32_t size)
{
    BufferDesc desc{};
    desc.size = static_cast<uint64_t>(size) * size * 4 * sizeof(uint16_t);
    desc.usage = static_cast<uint32_t>(BufferUsage::TransferDst);
    desc.memoryUsage = BufferMemoryUsage::Readback;
    const BufferHandle readback = device.CreateBuffer(desc);
    auto list = device.CreateCommandList(IDevice::QueueType::Graphics);
    list->Begin();
    list->CopyTextureToBuffer(texture, readback, size, size);
    list->End();
    device.ExecuteCommandLists({list.get()});
    device.WaitForIdle();
    std::vector<uint16_t> values(static_cast<size_t>(size) * size * 4);
    std::memcpy(values.data(), device.MapBuffer(readback), values.size() * sizeof(uint16_t));
    device.UnmapBuffer(readback);
    device.DestroyBuffer(readback);
    return values;
}

} // namespace

TEST(MetalSpatialUpscaler, BothMetalThreeAndMetalFourHaveASpatialUpscaler)
{
    for (const bool disableMetal4 : {false, true})
    {
        const ScopedEnvVar metalMode("GE_METAL_DISABLE_METAL4", disableMetal4 ? "1" : "0");
        auto device = CreateMetalDevice();
        if (!device)
            GTEST_SKIP() << "Metal backend unavailable";

        SpatialUpscalerDesc desc{};
        desc.InputWidth = kInputSize;
        desc.InputHeight = kInputSize;
        desc.OutputWidth = kOutputSize;
        desc.OutputHeight = kOutputSize;
        const std::unique_ptr<ISpatialUpscaler> upscaler = device->CreateSpatialUpscaler(desc);
        EXPECT_NE(upscaler, nullptr) << "disableMetal4=" << disableMetal4;
        device->Shutdown();
    }
}

TEST(MetalSpatialUpscaler, DisableEnvDisablesBothUpscalers)
{
    const ScopedEnvVar disableFx("GE_METAL_DISABLE_METALFX", "1");
    for (const bool disableMetal4 : {false, true})
    {
        const ScopedEnvVar metalMode("GE_METAL_DISABLE_METAL4", disableMetal4 ? "1" : "0");
        auto device = CreateMetalDevice();
        if (!device)
            GTEST_SKIP() << "Metal backend unavailable";

        TemporalUpscalerDesc tDesc{};
        tDesc.InputWidth = kInputSize;
        tDesc.InputHeight = kInputSize;
        tDesc.OutputWidth = kOutputSize;
        tDesc.OutputHeight = kOutputSize;
        EXPECT_EQ(device->CreateTemporalUpscaler(tDesc), nullptr) << "disableMetal4=" << disableMetal4;

        SpatialUpscalerDesc sDesc{};
        sDesc.InputWidth = kInputSize;
        sDesc.InputHeight = kInputSize;
        sDesc.OutputWidth = kOutputSize;
        sDesc.OutputHeight = kOutputSize;
        EXPECT_EQ(device->CreateSpatialUpscaler(sDesc), nullptr) << "disableMetal4=" << disableMetal4;
        device->Shutdown();
    }
}

TEST(MetalSpatialUpscaler, ReconstructsHdrPatternOnMetalThreeAndFour)
{
    for (const bool disableMetal4 : {false, true})
    {
        const ScopedEnvVar metalMode("GE_METAL_DISABLE_METAL4", disableMetal4 ? "1" : "0");
        auto device = CreateMetalDevice();
        if (!device)
            GTEST_SKIP() << "Metal backend unavailable";

        SpatialUpscalerDesc desc{};
        desc.InputWidth = kInputSize;
        desc.InputHeight = kInputSize;
        desc.OutputWidth = kOutputSize;
        desc.OutputHeight = kOutputSize;
        desc.ColorFormat = TextureFormat::R16G16B16A16_FLOAT;
        desc.OutputFormat = TextureFormat::R16G16B16A16_FLOAT;
        desc.ColorMode = SpatialUpscalerColorMode::HDR;

        std::unique_ptr<ISpatialUpscaler> upscaler = device->CreateSpatialUpscaler(desc);
        ASSERT_NE(upscaler, nullptr) << "disableMetal4=" << disableMetal4;

        const TextureHandle color = CreateTexture(*device, kInputSize, desc.ColorFormat, TextureUsage::ShaderResource);
        const TextureHandle output =
            CreateTexture(*device, kOutputSize, desc.OutputFormat,
                          TextureUsage::ShaderResource | TextureUsage::UnorderedAccess | TextureUsage::RenderTarget);

        std::vector<uint16_t> inputHalf(static_cast<size_t>(kInputSize) * kInputSize * 4, 0);
        for (uint32_t y = 0; y < kInputSize; ++y)
        {
            for (uint32_t x = 0; x < kInputSize; ++x)
            {
                const float value = SpatialPattern(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f) * kHdrScale;
                const uint16_t h = Mathematics::FloatToHalf(value);
                const size_t texel = (static_cast<size_t>(y) * kInputSize + x) * 4;
                inputHalf[texel] = inputHalf[texel + 1] = inputHalf[texel + 2] = h;
                inputHalf[texel + 3] = Mathematics::FloatToHalf(1.0f);
            }
        }
        UploadHalf4(*device, color, kInputSize, inputHalf);

        SpatialUpscalerFrame frame{};
        frame.Color = color;
        frame.Output = output;
        auto list = device->CreateCommandList(IDevice::QueueType::Graphics);
        list->Begin();
        ASSERT_TRUE(upscaler->Encode(*list, frame)) << "disableMetal4=" << disableMetal4;
        list->End();
        device->ExecuteCommandLists({list.get()});
        device->WaitForIdle();

        const std::vector<uint16_t> resultHalf = ReadbackHalf4(*device, output, kOutputSize);
        constexpr uint32_t kMargin = 8;
        const float scale = static_cast<float>(kInputSize) / static_cast<float>(kOutputSize);
        double error = 0.0;
        uint32_t count = 0;
        for (uint32_t y = kMargin; y < kOutputSize - kMargin; ++y)
        {
            for (uint32_t x = kMargin; x < kOutputSize - kMargin; ++x)
            {
                const float v = Mathematics::HalfToFloat(resultHalf[(static_cast<size_t>(y) * kOutputSize + x) * 4]);
                ASSERT_TRUE(std::isfinite(v));
                const float expected =
                    SpatialPattern((static_cast<float>(x) + 0.5f) * scale, (static_cast<float>(y) + 0.5f) * scale);
                error += std::abs(v / kHdrScale - expected);
                ++count;
            }
        }
        const float meanError = static_cast<float>(error / count);
        EXPECT_LT(meanError, 0.15f) << "disableMetal4=" << disableMetal4 << " meanError=" << meanError;

        device->DestroyTexture(output);
        device->DestroyTexture(color);
        device->Shutdown();
    }
}

} // namespace GameEngine::Rendering::Tests
