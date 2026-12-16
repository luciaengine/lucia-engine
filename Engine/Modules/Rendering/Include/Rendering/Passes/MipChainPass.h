#pragma once

#include "Rendering/Core/RenderGraph/RGFrame.h"

#include <span>

namespace GameEngine::Rendering
{
class IDevice;
struct PipelineFormatKey;
}

namespace GameEngine::Rendering::Passes
{

/// Builds mips 1..N-1 of a 2D texture from its mip 0: one raster pass for each mip, which reads the mip
/// above it through a linear filter. A mip of half the size takes the box mean of each 2x2 block.
struct MipChainParamsRG
{
    /// Single sample, one layer, RenderTarget and ShaderResource usage, N mips.
    RenderGraph::RGTexture Texture{};
    /// One view of each mip of the texture, mip i at index i; at least N-1 views. The owner of the texture
    /// makes them and keeps them alive while frames that read them are in flight.
    std::span<const TextureViewHandle> MipViews{};
};

/// Declares the passes in mip order. False, with one error that names the pass, when the parameters are
/// refused (fewer than two mips, too few views, more than one sample or layer) or the copy package does not
/// load; then no pass is declared.
bool AddMipChainPassesRG(RenderGraph::RGFrame& frame, const MipChainParamsRG& params,
                         const char* passName = "MipChain");

/// Interns and requests the mip-chain downsample graphics pipeline ahead of record.
void RequestMipChainPipeline(IDevice& device, const PipelineFormatKey& formats);

/// Releases the per-device sampler. Safe to call more than once and with a null device.
void CleanupMipChainPassForDevice(IDevice* device);

} // namespace GameEngine::Rendering::Passes
