// Headless Metal 3 + Metal 4 tests for MTLFXFrameInterpolator behind
// IDevice::CreateFrameInterpolator.

#include <gtest/gtest.h>

#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/FrameInterpolator.h"

#include "../Source/Metal/MetalDevice.h"
#include "MetalShippedTestSupport.h"
#include "ScopedEnvVar.h"

#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

namespace GameEngine::Rendering::Tests
{
namespace
{

constexpr uint32_t kExtent = 64;

TextureHandle CreateTex(IDevice& device, uint32_t size, TextureFormat format, TextureUsage usage)
{
    TextureDesc desc{};
    desc.width = size;
    desc.height = size;
    desc.format = static_cast<uint32_t>(format);
    desc.usage = static_cast<uint32_t>(usage | TextureUsage::TransferSrc | TextureUsage::TransferDst);
    return device.CreateTexture(desc);
}

void UploadFloats(IDevice& device, TextureHandle texture, uint32_t size, const std::vector<float>& values)
{
    BufferDesc desc{};
    desc.size = values.size() * sizeof(float);
    desc.usage = static_cast<uint32_t>(BufferUsage::TransferSrc);
    const BufferHandle staging = device.CreateBuffer(desc);
    device.UpdateBuffer(staging, 0, desc.size, values.data());
    auto list = device.CreateCommandList(IDevice::QueueType::Graphics);
    list->Begin();
    list->CopyBufferToTextureSubresource(staging, texture, 0, 0, size, size, 0, 0, 1, 0);
    list->End();
    device.ExecuteCommandLists({list.get()});
    device.WaitForIdle();
    device.DestroyBuffer(staging);
}

std::vector<float> ReadbackFloats(IDevice& device, TextureHandle texture, uint32_t size, uint32_t channels)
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
    std::vector<float> out(static_cast<size_t>(size) * size * channels);
    std::memcpy(out.data(), device.MapBuffer(readback), out.size() * sizeof(float));
    device.UnmapBuffer(readback);
    device.DestroyBuffer(readback);
    return out;
}

FrameInterpolatorDesc MakeInterpolatorDesc()
{
    FrameInterpolatorDesc desc{};
    desc.InputWidth = kExtent;
    desc.InputHeight = kExtent;
    desc.OutputWidth = kExtent;
    desc.OutputHeight = kExtent;
    desc.ColorFormat = TextureFormat::R32G32B32A32_FLOAT;
    desc.OutputFormat = TextureFormat::R32G32B32A32_FLOAT;
    desc.DepthFormat = TextureFormat::D32_FLOAT;
    desc.MotionFormat = TextureFormat::R32G32_FLOAT;
    return desc;
}

void VerifyInterpolation(IDevice& device)
{
    const FrameInterpolatorDesc desc = MakeInterpolatorDesc();
    std::unique_ptr<IFrameInterpolator> interpolator = device.CreateFrameInterpolator(desc);
    ASSERT_NE(interpolator, nullptr);

    const TextureHandle color = CreateTex(device, kExtent, desc.ColorFormat, TextureUsage::ShaderResource);
    const TextureHandle prevColor = CreateTex(device, kExtent, desc.ColorFormat, TextureUsage::ShaderResource);
    const TextureHandle depth =
        CreateTex(device, kExtent, desc.DepthFormat, TextureUsage::ShaderResource | TextureUsage::DepthStencil);
    const TextureHandle motion = CreateTex(device, kExtent, desc.MotionFormat, TextureUsage::ShaderResource);
    const TextureHandle output =
        CreateTex(device, kExtent, desc.OutputFormat,
                  TextureUsage::ShaderResource | TextureUsage::UnorderedAccess | TextureUsage::RenderTarget);

    const size_t pxCount = static_cast<size_t>(kExtent) * kExtent;
    std::vector<float> prevData(pxCount * 4, 0.0f);
    std::vector<float> currData(pxCount * 4, 0.0f);
    std::vector<float> depthData(pxCount, 0.4f);
    std::vector<float> motionData(pxCount * 2, 0.0f);

    for (size_t i = 0; i < pxCount; ++i)
    {
        prevData[i * 4 + 0] = 0.25f;
        prevData[i * 4 + 1] = 0.25f;
        prevData[i * 4 + 2] = 0.25f;
        prevData[i * 4 + 3] = 1.0f;

        currData[i * 4 + 0] = 0.75f;
        currData[i * 4 + 1] = 0.75f;
        currData[i * 4 + 2] = 0.75f;
        currData[i * 4 + 3] = 1.0f;
    }

    UploadFloats(device, prevColor, kExtent, prevData);
    UploadFloats(device, color, kExtent, currData);
    UploadFloats(device, depth, kExtent, depthData);
    UploadFloats(device, motion, kExtent, motionData);

    for (int f = 0; f < 2; ++f)
    {
        FrameInterpolatorFrame frame{};
        frame.Color = color;
        frame.PrevColor = prevColor;
        frame.Depth = depth;
        frame.Motion = motion;
        frame.Output = output;
        frame.DeltaTime = 1.0f / 60.0f;
        frame.NearPlane = 0.1f;
        frame.FarPlane = 200.0f;
        frame.FieldOfViewRadians = 1.0471976f;
        frame.AspectRatio = 1.0f;
        frame.Reset = (f == 0);
        frame.DepthReversed = true;

        auto list = device.CreateCommandList(IDevice::QueueType::Graphics);
        list->Begin();
        ASSERT_TRUE(interpolator->Encode(*list, frame));
        list->End();
        device.ExecuteCommandLists({list.get()});
        device.WaitForIdle();
    }

    const std::vector<float> pixels = ReadbackFloats(device, output, kExtent, 4);
    double sumLuma = 0.0;
    for (size_t i = 0; i < pxCount; ++i)
    {
        const float r = pixels[i * 4 + 0];
        const float g = pixels[i * 4 + 1];
        const float b = pixels[i * 4 + 2];
        ASSERT_TRUE(std::isfinite(r) && std::isfinite(g) && std::isfinite(b));
        sumLuma += (r + g + b) / 3.0;
    }
    const double meanLuma = sumLuma / static_cast<double>(pxCount);
    EXPECT_GT(meanLuma, 0.15);
    EXPECT_LT(meanLuma, 1.0);

    device.DestroyTexture(output);
    device.DestroyTexture(motion);
    device.DestroyTexture(depth);
    device.DestroyTexture(prevColor);
    device.DestroyTexture(color);
}

TEST(MetalFrameInterpolator, RespectsEnvDisableAndInvalidExtents)
{
    for (const char* disableMetal4 : {"0", "1"})
    {
        const ScopedEnvVar no4("GE_METAL_DISABLE_METAL4", disableMetal4);
        const ScopedEnvVar disableFx("GE_METAL_DISABLE_METALFX", "1");
        auto device = CreateMetalDevice();
        ASSERT_NE(device, nullptr);
        EXPECT_EQ(device->CreateFrameInterpolator(MakeInterpolatorDesc()), nullptr)
            << "disableMetal4=" << disableMetal4;
    }

    const ScopedEnvVar enableFx("GE_METAL_DISABLE_METALFX", "0");
    auto device = CreateMetalDevice();
    ASSERT_NE(device, nullptr);
    FrameInterpolatorDesc zeroDesc = MakeInterpolatorDesc();
    zeroDesc.OutputHeight = 0;
    EXPECT_EQ(device->CreateFrameInterpolator(zeroDesc), nullptr);
}

TEST(MetalFrameInterpolator, InterpolatesFramesOnMetalThreeAndFour)
{
    for (const char* disableMetal4 : {"0", "1"})
    {
        const ScopedEnvVar no4("GE_METAL_DISABLE_METAL4", disableMetal4);
        const ScopedEnvVar enableFx("GE_METAL_DISABLE_METALFX", "0");
        auto device = CreateMetalDevice();
        ASSERT_NE(device, nullptr);
        EXPECT_EQ(static_cast<MetalDevice*>(device.get())->UsesMetal4(), std::string_view(disableMetal4) == "0");
        VerifyInterpolation(*device);
    }
}

} // namespace
} // namespace GameEngine::Rendering::Tests
