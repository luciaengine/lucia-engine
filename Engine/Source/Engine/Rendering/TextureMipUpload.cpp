#include "Engine/Rendering/TextureMipUpload.h"

#include "Assets/TextureCook.h"
#include "Logger/Logger.h"
#include "Mathematics/HalfFloat.h"
#include "Rendering/Utils/TextureUploadHelpers.h"

#include <cstring>
#include <string>
#include <vector>

namespace GameEngine
{

namespace
{

constexpr size_t kChannels = 4;

/// Level 0 as the mip builder reads it: RGBA8 bytes as given, or half floats widened to floats.
TextureCookMipLevel BaseLevel(const uint8_t* rgba, uint32_t width, uint32_t height, bool isHalf)
{
    TextureCookMipLevel level;
    level.Width = width;
    level.Height = height;
    const size_t values = static_cast<size_t>(width) * height * kChannels;
    if (!isHalf)
    {
        level.Bytes.assign(rgba, rgba + values);
        return level;
    }
    level.Bytes.resize(values * sizeof(float));
    for (size_t i = 0; i < values; ++i)
    {
        uint16_t half = 0;
        std::memcpy(&half, rgba + i * sizeof(uint16_t), sizeof(uint16_t));
        const float value = Mathematics::HalfToFloat(half);
        std::memcpy(level.Bytes.data() + i * sizeof(float), &value, sizeof(float));
    }
    return level;
}

/// Rewrites a level of floats as half floats, the layout of R16G16B16A16_FLOAT.
void NarrowToHalf(TextureCookMipLevel& level)
{
    const size_t values = level.Bytes.size() / sizeof(float);
    std::vector<uint8> halves(values * sizeof(uint16_t));
    for (size_t i = 0; i < values; ++i)
    {
        float value = 0.0f;
        std::memcpy(&value, level.Bytes.data() + i * sizeof(float), sizeof(float));
        const uint16_t half = Mathematics::FloatToHalf(value);
        std::memcpy(halves.data() + i * sizeof(uint16_t), &half, sizeof(uint16_t));
    }
    level.Bytes = std::move(halves);
}

} // namespace

Rendering::TextureHandle UploadRgbaWithMips(Rendering::IDevice* device,
                                            const uint8_t* rgba, uint32_t width, uint32_t height,
                                            Rendering::TextureFormat gpuFormat,
                                            const TextureCookSettings& cookSettings,
                                            bool srgb, const char* debugName,
                                            const char* stagingName, uint32_t& outLevels)
{
    outLevels = 0;
    const bool isHalf = gpuFormat == Rendering::TextureFormat::R16G16B16A16_FLOAT;
    if (!isHalf && gpuFormat != Rendering::TextureFormat::RGBA8_UNORM
        && gpuFormat != Rendering::TextureFormat::RGBA8_SRGB)
    {
        Logger::Log::Error("Texture upload '{}': the format {} is not RGBA8_UNORM, RGBA8_SRGB or R16G16B16A16_FLOAT.",
                           debugName, Rendering::ToString(gpuFormat));
        return {};
    }
    if (isHalf && srgb)
    {
        Logger::Log::Error("Texture upload '{}': half-float pixels are linear; pass srgb false.", debugName);
        return {};
    }
    std::vector<TextureCookMipLevel> mipChain;
    mipChain.push_back(BaseLevel(rgba, width, height, isHalf));
    std::string mipError;
    if (!BuildTextureCookMipChain(mipChain, ComputeTextureCookMipCount(width, height, cookSettings),
                                  isHalf, srgb, cookSettings, &mipError))
    {
        if (cookSettings.PreserveAlphaCoverage)
        {
            Logger::Log::Error("Texture upload '{}': alpha coverage mip build failed: {}", debugName, mipError);
            return {};
        }
        mipChain.resize(1);
    }
    if (isHalf)
    {
        for (TextureCookMipLevel& level : mipChain)
            NarrowToHalf(level);
    }
    const uint32_t mipLevels = static_cast<uint32_t>(mipChain.size());

    Rendering::TextureDesc textureDescription{};
    textureDescription.width = width;
    textureDescription.height = height;
    textureDescription.mipLevels = mipLevels;
    textureDescription.arrayLayers = 1;
    textureDescription.format = static_cast<uint32_t>(gpuFormat);
    textureDescription.usage = static_cast<uint32_t>(Rendering::TextureUsage::ShaderResource)
             | static_cast<uint32_t>(Rendering::TextureUsage::TransferDst);
    textureDescription.persistent = true;
    textureDescription.debugName = debugName;
    Rendering::TextureHandle texture = device->CreateTexture(textureDescription);
    if (!texture.IsValid())
        return {};
    std::vector<Rendering::TextureMipUploadEntry> mipEntries(mipChain.size());
    for (size_t level = 0; level < mipChain.size(); ++level)
        mipEntries[level] = {mipChain[level].Bytes.data(), mipChain[level].Bytes.size(),
                             mipChain[level].Width, mipChain[level].Height};
    if (!Rendering::UploadTextureMips(device, texture, mipEntries.data(),
                                      mipLevels, gpuFormat, stagingName))
    {
        device->DestroyTexture(texture);
        return {};
    }
    outLevels = mipLevels;
    return texture;
}

} // namespace GameEngine
