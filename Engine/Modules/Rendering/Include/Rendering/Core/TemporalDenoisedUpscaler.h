#pragma once

#include "Mathematics/Matrix4x4.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Handle.h"

#include <cstdint>

namespace GameEngine::Rendering
{

class CommandList;

/// Fixed descriptor of a hardware-accelerated temporal denoiser + upscaler
/// (MTLFXTemporalDenoisedScaler on Apple GPUs).
struct TemporalDenoisedUpscalerDesc
{
    uint32_t InputWidth = 0;
    uint32_t InputHeight = 0;
    uint32_t OutputWidth = 0;
    uint32_t OutputHeight = 0;
    TextureFormat ColorFormat = TextureFormat::R16G16B16A16_FLOAT;
    TextureFormat DepthFormat = TextureFormat::D32_FLOAT;
    TextureFormat MotionFormat = TextureFormat::R16G16_FLOAT;
    TextureFormat DiffuseAlbedoFormat = TextureFormat::R16G16B16A16_FLOAT;
    TextureFormat SpecularAlbedoFormat = TextureFormat::R16G16B16A16_FLOAT;
    TextureFormat NormalFormat = TextureFormat::R16G16B16A16_FLOAT;
    TextureFormat RoughnessFormat = TextureFormat::R16_FLOAT;
    TextureFormat OutputFormat = TextureFormat::R16G16B16A16_FLOAT;
    TextureFormat ReactiveMaskFormat = TextureFormat::Unknown;
    TextureFormat SpecularHitDistanceFormat = TextureFormat::Unknown;
    TextureFormat DenoiseStrengthMaskFormat = TextureFormat::Unknown;
    TextureFormat TransparencyOverlayFormat = TextureFormat::Unknown;
    bool AutoExposureEnabled = false;

    bool operator==(const TemporalDenoisedUpscalerDesc&) const = default;
};

/// Per-frame inputs for ITemporalDenoisedUpscaler::Encode. Depth is reverse-Z.
struct TemporalDenoisedUpscalerFrame
{
    TextureHandle Color;
    TextureHandle Depth;
    TextureHandle Motion;
    TextureHandle DiffuseAlbedo;
    TextureHandle SpecularAlbedo;
    TextureHandle Normal;
    TextureHandle Roughness;
    TextureHandle Output;
    TextureHandle Exposure;
    TextureHandle ReactiveMask;
    TextureHandle SpecularHitDistance;
    TextureHandle DenoiseStrengthMask;
    TextureHandle TransparencyOverlay;
    Mathematics::Matrix4x4 WorldToView = Mathematics::Matrix4x4::Identity();
    Mathematics::Matrix4x4 ViewToClip = Mathematics::Matrix4x4::Identity();
    float JitterX = 0.0f;
    float JitterY = 0.0f;
    float MotionScaleX = 1.0f;
    float MotionScaleY = 1.0f;
    float PreExposure = 1.0f;
    bool Reset = false;
    bool DepthReversed = true;
};

/// Device-backed temporal ray-traced denoiser + upscaler for one view.
class ITemporalDenoisedUpscaler
{
  public:
    virtual ~ITemporalDenoisedUpscaler() = default;

    virtual const TemporalDenoisedUpscalerDesc& GetDesc() const = 0;

    /// Records denoising + upscaling for @p frame into @p cmd.
    virtual bool Encode(CommandList& cmd, const TemporalDenoisedUpscalerFrame& frame) = 0;
};

} // namespace GameEngine::Rendering
