#include "DDGICaseKernel.h"
#include "TestDeviceHelper.h"
#include "Rendering/Utils/TextureUploadHelpers.h"

#include <cmath>
#include <gtest/gtest.h>

namespace
{
TEST(MeshDistanceField, SamplesInterpolatedSlicesAndFindsTheBackOfTheSlab)
{
    using namespace GameEngine::Rendering;
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No graphics device available";

    constexpr uint32_t size = 17;
    std::vector<uint8_t> pixels(size * size * size * 4, 255);
    for (uint32_t z = 0; z < size; ++z)
    {
        const float distance = std::abs(float(z) / (size - 1) - 0.5f) - 0.25f;
        const auto value = static_cast<uint16_t>(std::lround((distance * 0.5f + 0.5f) * 65535.0f));
        for (uint32_t y = 0; y < size; ++y)
            for (uint32_t x = 0; x < size; ++x)
            {
                const size_t offset = ((y * size + z) * size + x) * 4;
                pixels[offset] = uint8_t(value >> 8);
                pixels[offset + 1] = uint8_t(value & 255);
            }
    }
    TextureDesc desc{};
    desc.width = size * size;
    desc.height = size;
    desc.depth = desc.mipLevels = desc.sampleCount = desc.arrayLayers = 1;
    desc.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    desc.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
    const auto texture = device->CreateTexture(desc);
    ASSERT_TRUE(texture.IsValid());
    const TextureUploadEntry upload{texture, pixels.data(), desc.width, desc.height, 1, desc.width * 4u};
    ASSERT_TRUE(UploadTexturesBatched(device.get(), &upload, 1));
    const auto sampler = device->CreateSampler(SamplerDesc::MaterialLinearClamp("MeshFieldTest"));
    ASSERT_TRUE(sampler.IsValid());
    DDGICaseKernel kernel;
    std::string error;
    ASSERT_TRUE(kernel.Load(*device, "mesh_field_sample_test", error, texture, sampler)) << error;
    using Value = DDGICaseKernel::Result;
    const auto actual = kernel.Run(std::vector<Value>{{0.5f, 0.5f, 0.28125f, 0}, {0.5f, 0.5f, 0.25f, 1},
                                                      {0.5f, 0.5f, 0.25f, 0}, {1.01f, 0.5f, 0.5f, 0}});
    device->DestroySampler(sampler);
    device->DestroyTexture(texture);
    ASSERT_EQ(actual.size(), 4u);
    EXPECT_NEAR(actual[0][0], -0.03125f, 0.001f);
    EXPECT_EQ(actual[0][1], 1.0f);
    EXPECT_NEAR(actual[1][2], -1.0f, 0.001f);
    EXPECT_NEAR(actual[2][2], 1.0f, 0.001f);
    EXPECT_NEAR(actual[2][3], 0.5f, 0.001f);
    EXPECT_EQ(actual[3], (Value{1e6f, 0, 1, 0}));
}
}
