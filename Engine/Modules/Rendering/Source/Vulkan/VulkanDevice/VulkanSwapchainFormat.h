#pragma once

#include "Rendering/Core/Device.h"

#include <vulkan/vulkan.h>

#include <algorithm>
#include <span>

namespace GameEngine::Rendering
{

// The encoder and pipeline need a supported pixel format and color space together.
// Some portability drivers list PQ and HLG for every format but only honor linear scRGB.
inline VkSurfaceFormatKHR SelectVulkanSurfaceFormat(std::span<const VkSurfaceFormatKHR> available,
                                                    HdrOutputState& state, bool portability,
                                                    bool preferTenBitSdr, bool preferUnormSdr)
{
    auto has = [available](VkFormat format, VkColorSpaceKHR space)
    {
        return std::any_of(available.begin(), available.end(), [=](VkSurfaceFormatKHR pair)
        {
            return pair.format == format && pair.colorSpace == space;
        });
    };

    // Only A2B10 has a round-trip mapping through TextureFormat::RGB10A2_UNORM.
    constexpr VkFormat tenBit = VK_FORMAT_A2B10G10R10_UNORM_PACK32;
    constexpr VkFormat fp16 = VK_FORMAT_R16G16B16A16_SFLOAT;
    const bool preferFloat = state.swapchainBitDepth == HdrSwapchainBitDepth::Float16;
    auto hdrFormat = [&](VkColorSpaceKHR space)
    {
        if (!portability)
        {
            for (const VkFormat format : {preferFloat ? fp16 : tenBit, preferFloat ? tenBit : fp16})
                if (has(format, space))
                    return format;
        }
        return VK_FORMAT_UNDEFINED;
    };

    constexpr VkColorSpaceKHR pq = VK_COLOR_SPACE_HDR10_ST2084_EXT;
    constexpr VkColorSpaceKHR hlg = VK_COLOR_SPACE_HDR10_HLG_EXT;
    constexpr VkColorSpaceKHR scRgb = VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT;
    const VkFormat pqFormat = hdrFormat(pq);
    const VkFormat hlgFormat = hdrFormat(hlg);
    HdrDisplayInfo& display = state.display;
    display.supportsHDR10_PQ = pqFormat != VK_FORMAT_UNDEFINED;
    display.supportsHLG = hlgFormat != VK_FORMAT_UNDEFINED;
    display.supportsScRGB = has(fp16, scRgb);
    display.supportsHDR10Plus = false;
    display.hdrAvailable = display.supportsHDR10_PQ || display.supportsHLG || display.supportsScRGB;

    auto selectHdr = [&display](VkFormat format, VkColorSpaceKHR space)
    {
        display.swapchainBitDepth = format == fp16 ? HdrSwapchainBitDepth::Float16 : HdrSwapchainBitDepth::Bit10;
        return VkSurfaceFormatKHR{format, space};
    };
    if (state.enabled && state.requestedMode != HdrOutputMode::Off)
    {
        HdrOutputMode mode = ResolveHdrOutputMode(state.requestedMode, display);
        // Prefer linear FP16 for floating-point Auto and for unsupported saved encodings.
        if (mode == HdrOutputMode::Off || (state.requestedMode == HdrOutputMode::Auto && preferFloat))
            mode = display.supportsScRGB ? HdrOutputMode::ScRGB : ResolveHdrOutputMode(HdrOutputMode::Auto, display);
        if (mode == HdrOutputMode::HDR10_PQ)
            return selectHdr(pqFormat, pq);
        if (mode == HdrOutputMode::HLG)
            return selectHdr(hlgFormat, hlg);
        if (mode == HdrOutputMode::ScRGB)
            return selectHdr(fp16, scRgb);
    }

    constexpr VkColorSpaceKHR sdr = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    if (preferTenBitSdr && has(tenBit, sdr))
        return {tenBit, sdr};
    if (preferUnormSdr)
    {
        for (const VkFormat format : {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM})
            if (has(format, sdr))
                return {format, sdr};
    }
    for (const VkFormat format : {VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_SRGB, tenBit})
        if (has(format, sdr))
            return {format, sdr};
    for (const auto& pair : available)
        if (pair.colorSpace == sdr && (pair.format == VK_FORMAT_B8G8R8A8_UNORM || pair.format == VK_FORMAT_R8G8B8A8_UNORM))
            return pair;
    return {VK_FORMAT_UNDEFINED, sdr};
}

} // namespace GameEngine::Rendering
