#include "MetalHdrOutput.h"

#include <algorithm>

namespace GameEngine
{
namespace Rendering
{

std::optional<MetalHdrOutputRequest> MetalStartupHdrRequest(const DeviceDesc& desc)
{
    if (!desc.hdrEnabled || desc.hdrMode == HdrOutputMode::Off)
    {
        return std::nullopt;
    }
    return MetalHdrOutputRequest{desc.hdrMode, desc.hdrStaticMetadata, desc.hdrSwapchainBitDepth};
}

void UpdateMetalEdrHeadroom(HdrOutputState& state, const MetalEdrHeadroom& headroom)
{
    HdrDisplayInfo& display = state.display;
    display.paperWhiteNits = state.staticMetadata.paperWhiteNits;
    display.maxLuminance = std::max(1.0f, headroom.potential) * display.paperWhiteNits;
    display.maxFullFrameLuminance = display.maxLuminance;
    display.currentHeadroom = std::max(1.0f, headroom.current);
    display.outputMaxLinearValue = GetHdrOutputMaxLinearValue(state);
}

HdrOutputState ResolveMetalHdrOutputState(HdrOutputState state, HdrOutputMode mode,
                                          const HdrStaticMetadata* metadata, HdrSwapchainBitDepth bitDepth,
                                          const MetalEdrHeadroom& headroom)
{
    state.enabled = mode != HdrOutputMode::Off;
    state.requestedMode = mode;
    if (metadata != nullptr)
    {
        state.staticMetadata = *metadata;
    }

    state.swapchainBitDepth = bitDepth;
    HdrDisplayInfo& display = state.display;
    display = {};
    display.name = "EDR";
    display.activeMonitor = true;
    display.hdrAvailable = headroom.potential > 1.0f || headroom.forced;
    display.supportsScRGB = display.hdrAvailable;
    display.requestedMode = mode;
    // A saved PQ or HLG preference still requests HDR. The layer accepts only extended linear RGB.
    state.activeMode = ResolveHdrOutputMode(state.enabled ? HdrOutputMode::Auto : HdrOutputMode::Off, display);
    display.resolvedMode = state.activeMode;
    display.hdrActive = state.activeMode == HdrOutputMode::ScRGB;
    if (display.hdrActive)
    {
        display.swapchainBitDepth = HdrSwapchainBitDepth::Float16;
        if (mode != HdrOutputMode::Auto && mode != HdrOutputMode::ScRGB)
            display.diagnosticHints.emplace_back("Using linear EDR for the requested HDR transfer.");
    }
    if (headroom.forced)
        display.diagnosticHints.emplace_back("GE_METAL_FORCE_EDR active: EDR forced for diagnostics");
    UpdateMetalEdrHeadroom(state, headroom);
    return state;
}

} // namespace Rendering
} // namespace GameEngine
