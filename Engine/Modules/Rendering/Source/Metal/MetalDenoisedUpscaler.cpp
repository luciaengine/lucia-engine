#include "MetalDenoisedUpscaler.h"

#include "Metal4/Metal4CommandList.h"
#include "Metal4/Metal4Context.h"
#include "MetalCommand/MetalCommandList.h"
#include "MetalDevice.h"
#include "MetalMappings.h"

#include "Logger/Logger.h"

#include <Metal/Metal.hpp>
#include <MetalFX/MetalFX.hpp>
#include <simd/simd.h>

namespace GameEngine::Rendering
{
namespace
{

simd::float4x4 ToSimdMatrix(const Mathematics::Matrix4x4& m)
{
    simd::float4x4 out{};
    for (int col = 0; col < 4; ++col)
    {
        out.columns[col] = simd::make_float4(m[col][0], m[col][1], m[col][2], m[col][3]);
    }
    return out;
}

MTLFX::TemporalDenoisedScalerDescriptor* MakeDescriptor(const TemporalDenoisedUpscalerDesc& desc)
{
    MTLFX::TemporalDenoisedScalerDescriptor* descriptor = MTLFX::TemporalDenoisedScalerDescriptor::alloc()->init();
    descriptor->setColorTextureFormat(MetalMappings::ToMTLPixelFormat(desc.ColorFormat));
    descriptor->setDepthTextureFormat(MetalMappings::ToMTLPixelFormat(desc.DepthFormat));
    descriptor->setMotionTextureFormat(MetalMappings::ToMTLPixelFormat(desc.MotionFormat));
    descriptor->setDiffuseAlbedoTextureFormat(MetalMappings::ToMTLPixelFormat(desc.DiffuseAlbedoFormat));
    descriptor->setSpecularAlbedoTextureFormat(MetalMappings::ToMTLPixelFormat(desc.SpecularAlbedoFormat));
    descriptor->setNormalTextureFormat(MetalMappings::ToMTLPixelFormat(desc.NormalFormat));
    descriptor->setRoughnessTextureFormat(MetalMappings::ToMTLPixelFormat(desc.RoughnessFormat));
    descriptor->setOutputTextureFormat(MetalMappings::ToMTLPixelFormat(desc.OutputFormat));
    descriptor->setInputWidth(desc.InputWidth);
    descriptor->setInputHeight(desc.InputHeight);
    descriptor->setOutputWidth(desc.OutputWidth);
    descriptor->setOutputHeight(desc.OutputHeight);
    descriptor->setAutoExposureEnabled(desc.AutoExposureEnabled);
    if (desc.ReactiveMaskFormat != TextureFormat::Unknown)
    {
        descriptor->setReactiveMaskTextureEnabled(true);
        descriptor->setReactiveMaskTextureFormat(MetalMappings::ToMTLPixelFormat(desc.ReactiveMaskFormat));
    }
    if (desc.SpecularHitDistanceFormat != TextureFormat::Unknown)
    {
        descriptor->setSpecularHitDistanceTextureEnabled(true);
        descriptor->setSpecularHitDistanceTextureFormat(
            MetalMappings::ToMTLPixelFormat(desc.SpecularHitDistanceFormat));
    }
    if (desc.DenoiseStrengthMaskFormat != TextureFormat::Unknown)
    {
        descriptor->setDenoiseStrengthMaskTextureEnabled(true);
        descriptor->setDenoiseStrengthMaskTextureFormat(
            MetalMappings::ToMTLPixelFormat(desc.DenoiseStrengthMaskFormat));
    }
    if (desc.TransparencyOverlayFormat != TextureFormat::Unknown)
    {
        descriptor->setTransparencyOverlayTextureEnabled(true);
        descriptor->setTransparencyOverlayTextureFormat(
            MetalMappings::ToMTLPixelFormat(desc.TransparencyOverlayFormat));
    }
    return descriptor;
}

} // namespace

std::unique_ptr<MetalDenoisedUpscaler> MetalDenoisedUpscaler::Create(
    MetalDevice& device, const TemporalDenoisedUpscalerDesc& desc)
{
    MTL::Device* mtlDevice = device.GetMTLDevice();
    if (mtlDevice == nullptr)
        return nullptr;
    if (desc.InputWidth == 0 || desc.InputHeight == 0 || desc.OutputWidth == 0 || desc.OutputHeight == 0)
        return nullptr;

    if (device.UsesMetal4())
    {
        Metal4Context* context4 = device.GetMetal4Context();
        MTL4::Compiler* compiler = context4 != nullptr ? context4->GetCompiler() : nullptr;
        if (compiler == nullptr || !MTLFX::TemporalDenoisedScalerDescriptor::supportsMetal4FX(mtlDevice))
            return nullptr;

        MTLFX::TemporalDenoisedScalerDescriptor* descriptor = MakeDescriptor(desc);
        NS::SharedPtr<MTL4FX::TemporalDenoisedScaler> scaler =
            NS::TransferPtr(descriptor->newTemporalDenoisedScaler(mtlDevice, compiler));
        descriptor->release();
        if (!scaler)
        {
            Logger::Log::Warning("MetalDenoisedUpscaler: MetalFX 4 cannot create denoised scaler {}x{} -> {}x{}",
                                 desc.InputWidth, desc.InputHeight, desc.OutputWidth, desc.OutputHeight);
            return nullptr;
        }
        return std::make_unique<MetalDenoisedUpscaler>(device, desc, std::move(scaler));
    }

    if (!MTLFX::TemporalDenoisedScalerDescriptor::supportsDevice(mtlDevice))
        return nullptr;

    MTLFX::TemporalDenoisedScalerDescriptor* descriptor = MakeDescriptor(desc);
    NS::SharedPtr<MTLFX::TemporalDenoisedScaler> scaler =
        NS::TransferPtr(descriptor->newTemporalDenoisedScaler(mtlDevice));
    descriptor->release();
    if (!scaler)
    {
        Logger::Log::Warning("MetalDenoisedUpscaler: MetalFX 3 cannot create denoised scaler {}x{} -> {}x{}",
                             desc.InputWidth, desc.InputHeight, desc.OutputWidth, desc.OutputHeight);
        return nullptr;
    }
    return std::make_unique<MetalDenoisedUpscaler>(device, desc, std::move(scaler));
}

MetalDenoisedUpscaler::MetalDenoisedUpscaler(MetalDevice& device,
                                             const TemporalDenoisedUpscalerDesc& desc,
                                             NS::SharedPtr<MTLFX::TemporalDenoisedScaler> scaler)
    : m_Device(device), m_Desc(desc), m_Scaler3(std::move(scaler))
{
}

MetalDenoisedUpscaler::MetalDenoisedUpscaler(MetalDevice& device,
                                             const TemporalDenoisedUpscalerDesc& desc,
                                             NS::SharedPtr<MTL4FX::TemporalDenoisedScaler> scaler)
    : m_Device(device), m_Desc(desc), m_Scaler4(std::move(scaler))
{
}

MetalDenoisedUpscaler::~MetalDenoisedUpscaler()
{
    if (m_Scaler3)
        m_Device.DeferRelease(m_Scaler3->retain());
    if (m_Scaler4)
        m_Device.DeferRelease(m_Scaler4->retain());
}

bool MetalDenoisedUpscaler::Encode(CommandList& cmd, const TemporalDenoisedUpscalerFrame& frame)
{
    MTLFX::TemporalDenoisedScalerBase* base = m_Scaler4
                                                  ? static_cast<MTLFX::TemporalDenoisedScalerBase*>(m_Scaler4.get())
                                                  : static_cast<MTLFX::TemporalDenoisedScalerBase*>(m_Scaler3.get());
    if (base == nullptr)
        return false;

    MetalTexture* color = m_Device.GetMetalTexture(frame.Color);
    MetalTexture* depth = m_Device.GetMetalTexture(frame.Depth);
    MetalTexture* motion = m_Device.GetMetalTexture(frame.Motion);
    MetalTexture* diffuseAlbedo = m_Device.GetMetalTexture(frame.DiffuseAlbedo);
    MetalTexture* specularAlbedo = m_Device.GetMetalTexture(frame.SpecularAlbedo);
    MetalTexture* normal = m_Device.GetMetalTexture(frame.Normal);
    MetalTexture* roughness = m_Device.GetMetalTexture(frame.Roughness);
    MetalTexture* output = m_Device.GetMetalTexture(frame.Output);
    if (color == nullptr || depth == nullptr || motion == nullptr || diffuseAlbedo == nullptr ||
        specularAlbedo == nullptr || normal == nullptr || roughness == nullptr || output == nullptr)
    {
        return false;
    }

    auto getOptional = [&](TextureFormat fmt, TextureHandle handle, MetalTexture*& outTex) -> bool
    {
        if (fmt == TextureFormat::Unknown || !handle.IsValid())
        {
            outTex = nullptr;
            return true;
        }
        outTex = m_Device.GetMetalTexture(handle);
        return outTex != nullptr;
    };

    MetalTexture* exposure = frame.Exposure.IsValid() ? m_Device.GetMetalTexture(frame.Exposure) : nullptr;
    if (frame.Exposure.IsValid() && exposure == nullptr)
        return false;

    MetalTexture* reactive = nullptr;
    MetalTexture* hitDist = nullptr;
    MetalTexture* strength = nullptr;
    MetalTexture* transparency = nullptr;
    if (!getOptional(m_Desc.ReactiveMaskFormat, frame.ReactiveMask, reactive) ||
        !getOptional(m_Desc.SpecularHitDistanceFormat, frame.SpecularHitDistance, hitDist) ||
        !getOptional(m_Desc.DenoiseStrengthMaskFormat, frame.DenoiseStrengthMask, strength) ||
        !getOptional(m_Desc.TransparencyOverlayFormat, frame.TransparencyOverlay, transparency))
    {
        return false;
    }

    const bool validUsage =
        HasMetalTextureUsage(color->texture, base->colorTextureUsage()) &&
        HasMetalTextureUsage(depth->texture, base->depthTextureUsage()) &&
        HasMetalTextureUsage(motion->texture, base->motionTextureUsage()) &&
        HasMetalTextureUsage(diffuseAlbedo->texture, base->diffuseAlbedoTextureUsage()) &&
        HasMetalTextureUsage(specularAlbedo->texture, base->specularAlbedoTextureUsage()) &&
        HasMetalTextureUsage(normal->texture, base->normalTextureUsage()) &&
        HasMetalTextureUsage(roughness->texture, base->roughnessTextureUsage()) &&
        HasMetalTextureUsage(output->texture, base->outputTextureUsage()) &&
        (reactive == nullptr || HasMetalTextureUsage(reactive->texture, base->reactiveTextureUsage())) &&
        (hitDist == nullptr || HasMetalTextureUsage(hitDist->texture, base->specularHitDistanceTextureUsage())) &&
        (strength == nullptr || HasMetalTextureUsage(strength->texture, base->denoiseStrengthMaskTextureUsage())) &&
        (transparency == nullptr ||
         HasMetalTextureUsage(transparency->texture, base->transparencyOverlayTextureUsage()));

    if (!validUsage)
    {
        if (!m_WarnedUsage)
        {
            m_WarnedUsage = true;
            Logger::Log::Error(
                "MetalTemporalDenoisedUpscaler: texture lacks required MetalFX usage (output needs {:#x}, has {:#x})",
                static_cast<uint64_t>(base->outputTextureUsage()),
                static_cast<uint64_t>(output->texture->usage()));
        }
        return false;
    }

    base->setColorTexture(color->texture);
    base->setDepthTexture(depth->texture);
    base->setMotionTexture(motion->texture);
    base->setDiffuseAlbedoTexture(diffuseAlbedo->texture);
    base->setSpecularAlbedoTexture(specularAlbedo->texture);
    base->setNormalTexture(normal->texture);
    base->setRoughnessTexture(roughness->texture);
    base->setOutputTexture(output->texture);
    base->setExposureTexture(exposure != nullptr ? exposure->texture : nullptr);
    if (m_Desc.ReactiveMaskFormat != TextureFormat::Unknown)
        base->setReactiveMaskTexture(reactive != nullptr ? reactive->texture : nullptr);
    if (m_Desc.SpecularHitDistanceFormat != TextureFormat::Unknown)
        base->setSpecularHitDistanceTexture(hitDist != nullptr ? hitDist->texture : nullptr);
    if (m_Desc.DenoiseStrengthMaskFormat != TextureFormat::Unknown)
        base->setDenoiseStrengthMaskTexture(strength != nullptr ? strength->texture : nullptr);
    if (m_Desc.TransparencyOverlayFormat != TextureFormat::Unknown)
        base->setTransparencyOverlayTexture(transparency != nullptr ? transparency->texture : nullptr);

    base->setWorldToViewMatrix(ToSimdMatrix(frame.WorldToView));
    base->setViewToClipMatrix(ToSimdMatrix(frame.ViewToClip));
    base->setJitterOffsetX(frame.JitterX);
    base->setJitterOffsetY(frame.JitterY);
    base->setMotionVectorScaleX(frame.MotionScaleX);
    base->setMotionVectorScaleY(frame.MotionScaleY);
    base->setPreExposure(frame.PreExposure);
    base->setShouldResetHistory(frame.Reset);
    base->setDepthReversed(frame.DepthReversed);

    if (m_Scaler4)
    {
        auto& list4 = static_cast<Metal4CommandList&>(cmd);
        MTL4::CommandBuffer* commandBuffer = list4.BeginExternalEncoding();
        if (commandBuffer == nullptr)
            return false;
        m_Scaler4->encodeToCommandBuffer(commandBuffer);
        list4.EndExternalEncoding();
        return true;
    }

    MTL::CommandBuffer* commandBuffer = static_cast<MetalCommandList&>(cmd).CommandBufferForExternalEncoding();
    if (commandBuffer == nullptr)
        return false;
    m_Scaler3->encodeToCommandBuffer(commandBuffer);
    return true;
}

} // namespace GameEngine::Rendering
