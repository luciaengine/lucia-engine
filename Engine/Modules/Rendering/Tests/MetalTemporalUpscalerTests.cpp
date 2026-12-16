// The MetalFX temporal upscaler behind IDevice::CreateTemporalUpscaler: it runs on both the Metal 3
// and Metal 4 paths, and its jitter, motion and exposure follow the TemporalUpscalerFrame contract.
// Each test upscales an analytic pattern over several frames twice, once by the contract and once
// against it, and requires the contract to reconstruct the pattern better.

#include <gtest/gtest.h>

#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/TemporalUpscaler.h"

#include "../Source/Metal/MetalDevice.h"
#include "MetalShippedTestSupport.h"
#include "ScopedEnvVar.h"

#include <array>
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
constexpr uint32_t kFrames = 24;
// Input pixels per frame that the pattern moves right in the motion test. The correct and the reversed
// history positions are 2 * kPatternSpeed apart, which must not be a multiple of the pattern period.
constexpr float kPatternSpeed = 1.25f;
// Scene brightness of the exposure test, and its exposure as R16_FLOAT bits: 2^-6 = 1/64.
constexpr float kBrightScene = 64.0f;
constexpr uint16_t kBrightSceneExposureHalf = 0x2400;

// A smooth pattern with detail between the input and the output resolution, at a position in input
// pixels.
float Pattern(float x, float y)
{
    constexpr float kPeriod = 3.0f;
    const float phase = 2.0f * std::numbers::pi_v<float> / kPeriod;
    return 0.5f + 0.25f * std::sin(phase * x) + 0.25f * std::sin(phase * 0.7f * y + 1.0f);
}

// The radical inverse of @p index in @p base, in [0, 1). The engine's HaltonSequence is in the Engine
// library, which this Rendering test does not link.
float RadicalInverse(uint32_t index, uint32_t base)
{
    float result = 0.0f;
    float fraction = 1.0f / static_cast<float>(base);
    for (uint32_t digits = index; digits > 0; digits /= base, fraction /= static_cast<float>(base))
        result += static_cast<float>(digits % base) * fraction;
    return result;
}

// Halton(2, 3) jitter, centred on zero.
std::array<float, 2> Jitter(uint32_t frame)
{
    return {RadicalInverse(frame + 1, 2) - 0.5f, RadicalInverse(frame + 1, 3) - 0.5f};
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

// Uploads @p bytes (tightly packed rows) into @p texture and waits.
void Upload(IDevice& device, TextureHandle texture, uint32_t size, const void* bytes, uint64_t byteCount)
{
    BufferDesc desc{};
    desc.size = byteCount;
    desc.usage = static_cast<uint32_t>(BufferUsage::TransferSrc);
    const BufferHandle staging = device.CreateBuffer(desc);
    device.UpdateBuffer(staging, 0, desc.size, bytes);
    auto list = device.CreateCommandList(IDevice::QueueType::Graphics);
    list->Begin();
    list->CopyBufferToTextureSubresource(staging, texture, 0, 0, size, size, 0, 0, 1, 0);
    list->End();
    device.ExecuteCommandLists({list.get()});
    device.WaitForIdle();
    device.DestroyBuffer(staging);
}

void Upload(IDevice& device, TextureHandle texture, uint32_t size, const std::vector<float>& values)
{
    Upload(device, texture, size, values.data(), values.size() * sizeof(float));
}

std::vector<float> Readback(IDevice& device, TextureHandle texture, uint32_t size, uint32_t channels)
{
    BufferDesc desc{};
    desc.size = static_cast<uint64_t>(size) * size * channels * sizeof(float);
    desc.usage = static_cast<uint32_t>(BufferUsage::TransferDst);
    desc.memoryUsage = BufferMemoryUsage::Readback;
    const BufferHandle readback = device.CreateBuffer(desc);
    auto list = device.CreateCommandList(IDevice::QueueType::Graphics);
    list->Begin();
    list->CopyTextureToBuffer(texture, readback, size, size);
    list->End();
    device.ExecuteCommandLists({list.get()});
    device.WaitForIdle();
    std::vector<float> values(static_cast<size_t>(size) * size * channels);
    std::memcpy(values.data(), device.MapBuffer(readback), values.size() * sizeof(float));
    device.UnmapBuffer(readback);
    device.DestroyBuffer(readback);
    return values;
}

// How the test drives one upscale: the sign the jitter and the motion are given to the upscaler with,
// and the scene brightness with the exposure texture that matches it.
struct Drive
{
    float JitterSign = 1.0f;
    float MotionSign = 1.0f;
    bool Moving = false;
    bool BrightScene = false;
    bool PassExposure = false;
};

// Upscales kFrames frames of the pattern and returns the mean absolute error of the last output, in
// pattern units.
float UpscaleError(IDevice& device, const Drive& drive)
{
    TemporalUpscalerDesc desc{};
    desc.InputWidth = kInputSize;
    desc.InputHeight = kInputSize;
    desc.OutputWidth = kOutputSize;
    desc.OutputHeight = kOutputSize;
    desc.ColorFormat = TextureFormat::R32G32B32A32_FLOAT;
    desc.OutputFormat = TextureFormat::R32G32B32A32_FLOAT;
    desc.MotionFormat = TextureFormat::R32G32_FLOAT;
    desc.DepthFormat = TextureFormat::D32_FLOAT;
    std::unique_ptr<ITemporalUpscaler> upscaler = device.CreateTemporalUpscaler(desc);
    EXPECT_NE(upscaler, nullptr);
    if (!upscaler)
        return 0.0f;

    const TextureHandle color = CreateTexture(device, kInputSize, desc.ColorFormat, TextureUsage::ShaderResource);
    const TextureHandle depth =
        CreateTexture(device, kInputSize, desc.DepthFormat, TextureUsage::ShaderResource | TextureUsage::DepthStencil);
    const TextureHandle motion = CreateTexture(device, kInputSize, desc.MotionFormat, TextureUsage::ShaderResource);
    const TextureHandle output = CreateTexture(device, kOutputSize, desc.OutputFormat,
                                               TextureUsage::ShaderResource | TextureUsage::UnorderedAccess |
                                                   TextureUsage::RenderTarget);
    const float brightness = drive.BrightScene ? kBrightScene : 1.0f;
    TextureHandle exposure{};
    if (drive.PassExposure)
    {
        exposure = CreateTexture(device, 1, TextureFormat::R16_FLOAT, TextureUsage::ShaderResource);
        Upload(device, exposure, 1, &kBrightSceneExposureHalf, sizeof(kBrightSceneExposureHalf));
    }

    // Reverse-Z depth of a flat surface; motion in input pixels, previous minus current.
    Upload(device, depth, kInputSize, std::vector<float>(kInputSize * kInputSize, 0.5f));
    std::vector<float> motionValues(kInputSize * kInputSize * 2, 0.0f);
    for (size_t texel = 0; texel < kInputSize * kInputSize; ++texel)
        motionValues[texel * 2] = drive.Moving ? -kPatternSpeed : 0.0f;
    Upload(device, motion, kInputSize, motionValues);

    float shift = 0.0f;
    for (uint32_t frame = 0; frame < kFrames; ++frame)
    {
        shift = drive.Moving ? kPatternSpeed * static_cast<float>(frame) : 0.0f;
        const std::array<float, 2> jitter = Jitter(frame);
        // The contract: a surface at unjittered position p is drawn at p + jitter, so the pixel centre
        // c shows the surface at c - jitter.
        std::vector<float> colorValues(kInputSize * kInputSize * 4, 1.0f);
        for (uint32_t y = 0; y < kInputSize; ++y)
        {
            for (uint32_t x = 0; x < kInputSize; ++x)
            {
                const float value = Pattern(static_cast<float>(x) + 0.5f - jitter[0] - shift,
                                            static_cast<float>(y) + 0.5f - jitter[1]);
                const size_t texel = (static_cast<size_t>(y) * kInputSize + x) * 4;
                colorValues[texel] = colorValues[texel + 1] = colorValues[texel + 2] = value * brightness;
            }
        }
        Upload(device, color, kInputSize, colorValues);

        TemporalUpscalerFrame encoded{};
        encoded.Color = color;
        encoded.Depth = depth;
        encoded.Motion = motion;
        encoded.Output = output;
        encoded.Exposure = exposure;
        encoded.JitterX = drive.JitterSign * jitter[0];
        encoded.JitterY = drive.JitterSign * jitter[1];
        encoded.MotionScaleX = drive.MotionSign;
        encoded.MotionScaleY = drive.MotionSign;
        encoded.Reset = frame == 0;
        auto list = device.CreateCommandList(IDevice::QueueType::Graphics);
        list->Begin();
        EXPECT_TRUE(upscaler->Encode(*list, encoded));
        list->End();
        device.ExecuteCommandLists({list.get()});
        device.WaitForIdle();
    }

    const std::vector<float> result = Readback(device, output, kOutputSize, 4);
    // Compare away from the borders, where the moving pattern enters without history.
    constexpr uint32_t kMargin = 8;
    const float scale = static_cast<float>(kInputSize) / static_cast<float>(kOutputSize);
    double error = 0.0;
    uint32_t count = 0;
    for (uint32_t y = kMargin; y < kOutputSize - kMargin; ++y)
    {
        for (uint32_t x = kMargin; x < kOutputSize - kMargin; ++x)
        {
            const float expected =
                Pattern((static_cast<float>(x) + 0.5f) * scale - shift, (static_cast<float>(y) + 0.5f) * scale);
            error += std::abs(result[(static_cast<size_t>(y) * kOutputSize + x) * 4] / brightness - expected);
            ++count;
        }
    }

    if (exposure.IsValid())
        device.DestroyTexture(exposure);
    device.DestroyTexture(output);
    device.DestroyTexture(motion);
    device.DestroyTexture(depth);
    device.DestroyTexture(color);
    return static_cast<float>(error / count);
}

} // namespace

TEST(MetalTemporalUpscaler, BothMetalThreeAndMetalFourHaveAnUpscaler)
{
    for (const bool disableMetal4 : {false, true})
    {
        const ScopedEnvVar metal3("GE_METAL_DISABLE_METAL4", disableMetal4 ? "1" : "0");
        auto device = CreateMetalDevice();
        if (!device)
            GTEST_SKIP() << "Metal backend unavailable";
        TemporalUpscalerDesc desc{};
        desc.InputWidth = kInputSize;
        desc.InputHeight = kInputSize;
        desc.OutputWidth = kOutputSize;
        desc.OutputHeight = kOutputSize;
        const std::unique_ptr<ITemporalUpscaler> upscaler = device->CreateTemporalUpscaler(desc);
        EXPECT_NE(upscaler, nullptr) << "disableMetal4=" << disableMetal4;
        device->Shutdown();
    }
}

TEST(MetalTemporalUpscaler, JitterFollowsTheContract)
{
    for (const bool disableMetal4 : {false, true})
    {
        const ScopedEnvVar metal3("GE_METAL_DISABLE_METAL4", disableMetal4 ? "1" : "0");
        auto device = CreateMetalDevice();
        if (!device)
            GTEST_SKIP() << "Metal backend unavailable";
        const float contract = UpscaleError(*device, {});
        const float reversed = UpscaleError(*device, {.JitterSign = -1.0f});
        EXPECT_LT(contract, reversed * 0.75f)
            << "disableMetal4=" << disableMetal4 << " contract error " << contract << ", reversed jitter error "
            << reversed;
        device->Shutdown();
    }
}

TEST(MetalTemporalUpscaler, MotionFollowsTheContract)
{
    for (const bool disableMetal4 : {false, true})
    {
        const ScopedEnvVar metal3("GE_METAL_DISABLE_METAL4", disableMetal4 ? "1" : "0");
        auto device = CreateMetalDevice();
        if (!device)
            GTEST_SKIP() << "Metal backend unavailable";
        const float contract = UpscaleError(*device, {.Moving = true});
        const float reversed = UpscaleError(*device, {.MotionSign = -1.0f, .Moving = true});
        EXPECT_LT(contract, reversed * 0.75f)
            << "disableMetal4=" << disableMetal4 << " contract error " << contract << ", reversed motion error "
            << reversed;
        device->Shutdown();
    }
}

TEST(MetalTemporalUpscaler, ExposureKeepsBrightDetail)
{
    for (const bool disableMetal4 : {false, true})
    {
        const ScopedEnvVar metal3("GE_METAL_DISABLE_METAL4", disableMetal4 ? "1" : "0");
        auto device = CreateMetalDevice();
        if (!device)
            GTEST_SKIP() << "Metal backend unavailable";
        const float withExposure = UpscaleError(*device, {.BrightScene = true, .PassExposure = true});
        const float withoutExposure = UpscaleError(*device, {.BrightScene = true});
        EXPECT_LT(withExposure, withoutExposure * 0.75f)
            << "disableMetal4=" << disableMetal4 << " error with the exposure " << withExposure << ", without "
            << withoutExposure;
        device->Shutdown();
    }
}

TEST(MetalTemporalUpscaler, ReactiveMaskEncodesOnMetalThreeAndFour)
{
    for (const bool disableMetal4 : {false, true})
    {
        const ScopedEnvVar metalMode("GE_METAL_DISABLE_METAL4", disableMetal4 ? "1" : "0");
        auto device = CreateMetalDevice();
        if (!device)
            GTEST_SKIP() << "Metal backend unavailable";

        TemporalUpscalerDesc desc{};
        desc.InputWidth = kInputSize;
        desc.InputHeight = kInputSize;
        desc.OutputWidth = kOutputSize;
        desc.OutputHeight = kOutputSize;
        desc.ColorFormat = TextureFormat::R32G32B32A32_FLOAT;
        desc.OutputFormat = TextureFormat::R32G32B32A32_FLOAT;
        desc.MotionFormat = TextureFormat::R32G32_FLOAT;
        desc.DepthFormat = TextureFormat::D32_FLOAT;
        desc.ReactiveMaskFormat = TextureFormat::R8_UNORM;
        std::unique_ptr<ITemporalUpscaler> upscaler = device->CreateTemporalUpscaler(desc);
        ASSERT_NE(upscaler, nullptr) << "disableMetal4=" << disableMetal4;

        const TextureHandle color = CreateTexture(*device, kInputSize, desc.ColorFormat, TextureUsage::ShaderResource);
        const TextureHandle depth = CreateTexture(*device, kInputSize, desc.DepthFormat,
                                                  TextureUsage::ShaderResource | TextureUsage::DepthStencil);
        const TextureHandle motion =
            CreateTexture(*device, kInputSize, desc.MotionFormat, TextureUsage::ShaderResource);
        const TextureHandle reactive =
            CreateTexture(*device, kInputSize, desc.ReactiveMaskFormat, TextureUsage::ShaderResource);
        const TextureHandle output =
            CreateTexture(*device, kOutputSize, desc.OutputFormat,
                          TextureUsage::ShaderResource | TextureUsage::UnorderedAccess | TextureUsage::RenderTarget);

        Upload(*device, depth, kInputSize, std::vector<float>(kInputSize * kInputSize, 0.5f));
        Upload(*device, motion, kInputSize, std::vector<float>(kInputSize * kInputSize * 2, 0.0f));
        std::vector<uint8_t> reactiveBytes(kInputSize * kInputSize, 0u);
        for (uint32_t y = 0; y < kInputSize; ++y)
        {
            for (uint32_t x = kInputSize / 2; x < kInputSize; ++x)
                reactiveBytes[y * kInputSize + x] = 255u;
        }
        Upload(*device, reactive, kInputSize, reactiveBytes.data(), reactiveBytes.size());

        for (uint32_t frame = 0; frame < 6; ++frame)
        {
            const std::array<float, 2> jitter = Jitter(frame);
            std::vector<float> colorValues(kInputSize * kInputSize * 4, 1.0f);
            for (uint32_t y = 0; y < kInputSize; ++y)
            {
                for (uint32_t x = 0; x < kInputSize; ++x)
                {
                    const float value = Pattern(static_cast<float>(x) + 0.5f - jitter[0],
                                                static_cast<float>(y) + 0.5f - jitter[1]);
                    const size_t texel = (static_cast<size_t>(y) * kInputSize + x) * 4;
                    colorValues[texel] = colorValues[texel + 1] = colorValues[texel + 2] = value;
                }
            }
            Upload(*device, color, kInputSize, colorValues);

            TemporalUpscalerFrame encoded{};
            encoded.Color = color;
            encoded.Depth = depth;
            encoded.Motion = motion;
            encoded.ReactiveMask = reactive;
            encoded.Output = output;
            encoded.JitterX = jitter[0];
            encoded.JitterY = jitter[1];
            encoded.Reset = frame == 0;
            auto list = device->CreateCommandList(IDevice::QueueType::Graphics);
            list->Begin();
            EXPECT_TRUE(upscaler->Encode(*list, encoded)) << "disableMetal4=" << disableMetal4;
            list->End();
            device->ExecuteCommandLists({list.get()});
            device->WaitForIdle();
        }

        const std::vector<float> result = Readback(*device, output, kOutputSize, 4);
        bool anyNonZero = false;
        for (float v : result)
        {
            ASSERT_TRUE(std::isfinite(v));
            if (v > 0.01f)
                anyNonZero = true;
        }
        EXPECT_TRUE(anyNonZero) << "disableMetal4=" << disableMetal4;

        device->DestroyTexture(output);
        device->DestroyTexture(reactive);
        device->DestroyTexture(motion);
        device->DestroyTexture(depth);
        device->DestroyTexture(color);
        device->Shutdown();
    }
}

} // namespace GameEngine::Rendering::Tests
