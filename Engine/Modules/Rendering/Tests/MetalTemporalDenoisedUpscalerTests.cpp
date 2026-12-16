// Headless Metal 3 + Metal 4 tests for MTLFXTemporalDenoisedScaler behind
// IDevice::CreateTemporalDenoisedUpscaler.

#include <gtest/gtest.h>

#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/TemporalDenoisedUpscaler.h"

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

constexpr uint32_t kInputSize = 32;
constexpr uint32_t kOutputSize = 64;

TextureHandle CreateTex(IDevice& device, uint32_t size, TextureFormat format, TextureUsage usage)
{
    TextureDesc desc{};
    desc.width = size;
    desc.height = size;
    desc.format = static_cast<uint32_t>(format);
    desc.usage = static_cast<uint32_t>(usage | TextureUsage::TransferSrc | TextureUsage::TransferDst);
    return device.CreateTexture(desc);
}

void UploadBytes(IDevice& device, TextureHandle texture, uint32_t size, const void* data, uint64_t byteCount)
{
    BufferDesc desc{};
    desc.size = byteCount;
    desc.usage = static_cast<uint32_t>(BufferUsage::TransferSrc);
    const BufferHandle staging = device.CreateBuffer(desc);
    device.UpdateBuffer(staging, 0, desc.size, data);
    auto list = device.CreateCommandList(IDevice::QueueType::Graphics);
    list->Begin();
    list->CopyBufferToTextureSubresource(staging, texture, 0, 0, size, size, 0, 0, 1, 0);
    list->End();
    device.ExecuteCommandLists({list.get()});
    device.WaitForIdle();
    device.DestroyBuffer(staging);
}

std::vector<float> ReadbackFloatTex(IDevice& device, TextureHandle texture, uint32_t size, uint32_t channels)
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

TemporalDenoisedUpscalerDesc MakeDesc()
{
    TemporalDenoisedUpscalerDesc desc{};
    desc.InputWidth = kInputSize;
    desc.InputHeight = kInputSize;
    desc.OutputWidth = kOutputSize;
    desc.OutputHeight = kOutputSize;
    desc.ColorFormat = TextureFormat::R32G32B32A32_FLOAT;
    desc.DepthFormat = TextureFormat::D32_FLOAT;
    desc.MotionFormat = TextureFormat::R32G32_FLOAT;
    desc.DiffuseAlbedoFormat = TextureFormat::R32G32B32A32_FLOAT;
    desc.SpecularAlbedoFormat = TextureFormat::R32G32B32A32_FLOAT;
    desc.NormalFormat = TextureFormat::R32G32B32A32_FLOAT;
    desc.RoughnessFormat = TextureFormat::R32_FLOAT;
    desc.OutputFormat = TextureFormat::R32G32B32A32_FLOAT;
    return desc;
}

void VerifyDenoisedUpscale(IDevice& device, bool withReactiveMask)
{
    TemporalDenoisedUpscalerDesc desc = MakeDesc();
    if (withReactiveMask)
        desc.ReactiveMaskFormat = TextureFormat::R8_UNORM;

    std::unique_ptr<ITemporalDenoisedUpscaler> upscaler = device.CreateTemporalDenoisedUpscaler(desc);
    ASSERT_NE(upscaler, nullptr);

    const TextureHandle color = CreateTex(device, kInputSize, desc.ColorFormat, TextureUsage::ShaderResource);
    const TextureHandle depth =
        CreateTex(device, kInputSize, desc.DepthFormat, TextureUsage::ShaderResource | TextureUsage::DepthStencil);
    const TextureHandle motion = CreateTex(device, kInputSize, desc.MotionFormat, TextureUsage::ShaderResource);
    const TextureHandle diffuseAlbedo =
        CreateTex(device, kInputSize, desc.DiffuseAlbedoFormat, TextureUsage::ShaderResource);
    const TextureHandle specularAlbedo =
        CreateTex(device, kInputSize, desc.SpecularAlbedoFormat, TextureUsage::ShaderResource);
    const TextureHandle normal = CreateTex(device, kInputSize, desc.NormalFormat, TextureUsage::ShaderResource);
    const TextureHandle roughness = CreateTex(device, kInputSize, desc.RoughnessFormat, TextureUsage::ShaderResource);
    const TextureHandle output =
        CreateTex(device, kOutputSize, desc.OutputFormat,
                  TextureUsage::ShaderResource | TextureUsage::UnorderedAccess | TextureUsage::RenderTarget);
    TextureHandle reactive{};
    if (withReactiveMask)
        reactive = CreateTex(device, kInputSize, desc.ReactiveMaskFormat, TextureUsage::ShaderResource);

    const size_t pxCount = static_cast<size_t>(kInputSize) * kInputSize;
    std::vector<float> colorData(pxCount * 4, 0.0f);
    std::vector<float> depthData(pxCount, 0.5f);
    std::vector<float> motionData(pxCount * 2, 0.0f);
    std::vector<float> diffuseData(pxCount * 4, 0.0f);
    std::vector<float> specData(pxCount * 4, 0.04f);
    std::vector<float> normalData(pxCount * 4, 0.0f);
    std::vector<float> roughData(pxCount, 0.45f);
    std::vector<uint8_t> reactiveData(pxCount, 128u);

    for (size_t i = 0; i < pxCount; ++i)
    {
        colorData[i * 4 + 0] = 0.8f;
        colorData[i * 4 + 1] = 0.5f;
        colorData[i * 4 + 2] = 0.25f;
        colorData[i * 4 + 3] = 1.0f;
        diffuseData[i * 4 + 0] = 0.8f;
        diffuseData[i * 4 + 1] = 0.5f;
        diffuseData[i * 4 + 2] = 0.25f;
        diffuseData[i * 4 + 3] = 1.0f;
        normalData[i * 4 + 1] = 1.0f;
        normalData[i * 4 + 3] = 1.0f;
    }

    UploadBytes(device, color, kInputSize, colorData.data(), colorData.size() * sizeof(float));
    UploadBytes(device, depth, kInputSize, depthData.data(), depthData.size() * sizeof(float));
    UploadBytes(device, motion, kInputSize, motionData.data(), motionData.size() * sizeof(float));
    UploadBytes(device, diffuseAlbedo, kInputSize, diffuseData.data(), diffuseData.size() * sizeof(float));
    UploadBytes(device, specularAlbedo, kInputSize, specData.data(), specData.size() * sizeof(float));
    UploadBytes(device, normal, kInputSize, normalData.data(), normalData.size() * sizeof(float));
    UploadBytes(device, roughness, kInputSize, roughData.data(), roughData.size() * sizeof(float));
    if (withReactiveMask)
        UploadBytes(device, reactive, kInputSize, reactiveData.data(), reactiveData.size());

    for (int f = 0; f < 3; ++f)
    {
        TemporalDenoisedUpscalerFrame frame{};
        frame.Color = color;
        frame.Depth = depth;
        frame.Motion = motion;
        frame.DiffuseAlbedo = diffuseAlbedo;
        frame.SpecularAlbedo = specularAlbedo;
        frame.Normal = normal;
        frame.Roughness = roughness;
        frame.ReactiveMask = reactive;
        frame.Output = output;
        frame.WorldToView = Mathematics::Matrix4x4::Identity();
        frame.ViewToClip = Mathematics::Matrix4x4::PerspectiveReverseZ(1.0f, 1.0f, 0.1f, 100.0f);
        frame.Reset = (f == 0);

        auto list = device.CreateCommandList(IDevice::QueueType::Graphics);
        list->Begin();
        ASSERT_TRUE(upscaler->Encode(*list, frame));
        list->End();
        device.ExecuteCommandLists({list.get()});
        device.WaitForIdle();
    }

    const std::vector<float> pixels = ReadbackFloatTex(device, output, kOutputSize, 4);
    double sumR = 0.0;
    for (size_t i = 0; i < static_cast<size_t>(kOutputSize) * kOutputSize; ++i)
    {
        const float r = pixels[i * 4 + 0];
        const float g = pixels[i * 4 + 1];
        const float b = pixels[i * 4 + 2];
        ASSERT_TRUE(std::isfinite(r) && std::isfinite(g) && std::isfinite(b));
        sumR += r;
    }
    const double meanR = sumR / static_cast<double>(kOutputSize * kOutputSize);
    EXPECT_GT(meanR, 0.3);
    EXPECT_LT(meanR, 1.5);

    if (reactive.IsValid())
        device.DestroyTexture(reactive);
    device.DestroyTexture(output);
    device.DestroyTexture(roughness);
    device.DestroyTexture(normal);
    device.DestroyTexture(specularAlbedo);
    device.DestroyTexture(diffuseAlbedo);
    device.DestroyTexture(motion);
    device.DestroyTexture(depth);
    device.DestroyTexture(color);
}

TEST(MetalTemporalDenoisedUpscaler, RespectsEnvDisableAndInvalidExtents)
{
    for (const char* disableMetal4 : {"0", "1"})
    {
        const ScopedEnvVar no4("GE_METAL_DISABLE_METAL4", disableMetal4);
        const ScopedEnvVar disableFx("GE_METAL_DISABLE_METALFX", "1");
        auto device = CreateMetalDevice();
        ASSERT_NE(device, nullptr);
        EXPECT_EQ(device->CreateTemporalDenoisedUpscaler(MakeDesc()), nullptr) << "disableMetal4=" << disableMetal4;
    }

    const ScopedEnvVar enableFx("GE_METAL_DISABLE_METALFX", "0");
    auto device = CreateMetalDevice();
    ASSERT_NE(device, nullptr);
    TemporalDenoisedUpscalerDesc zeroDesc = MakeDesc();
    zeroDesc.InputWidth = 0;
    EXPECT_EQ(device->CreateTemporalDenoisedUpscaler(zeroDesc), nullptr);
}

TEST(MetalTemporalDenoisedUpscaler, DenoisesAndUpscalesOnMetalThreeAndFour)
{
    for (const char* disableMetal4 : {"0", "1"})
    {
        const ScopedEnvVar no4("GE_METAL_DISABLE_METAL4", disableMetal4);
        const ScopedEnvVar enableFx("GE_METAL_DISABLE_METALFX", "0");
        auto device = CreateMetalDevice();
        ASSERT_NE(device, nullptr);
        EXPECT_EQ(static_cast<MetalDevice*>(device.get())->UsesMetal4(), std::string_view(disableMetal4) == "0");
        VerifyDenoisedUpscale(*device, false);
        VerifyDenoisedUpscale(*device, true);
    }
}

} // namespace
} // namespace GameEngine::Rendering::Tests
