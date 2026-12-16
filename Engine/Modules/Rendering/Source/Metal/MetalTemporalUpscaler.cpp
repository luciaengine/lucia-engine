#include "MetalTemporalUpscaler.h"

#include "Metal4/Metal4CommandList.h"
#include "Metal4/Metal4Context.h"
#include "MetalCommand/MetalCommandList.h"
#include "MetalDevice.h"
#include "MetalMappings.h"

#include "Logger/Logger.h"

#include <Metal/Metal.hpp>
#include <MetalFX/MetalFX.hpp>

namespace GameEngine::Rendering
{

namespace
{

MTLFX::TemporalScalerDescriptor* MakeDescriptor(const TemporalUpscalerDesc& desc)
{
    MTLFX::TemporalScalerDescriptor* descriptor = MTLFX::TemporalScalerDescriptor::alloc()->init();
    descriptor->setColorTextureFormat(MetalMappings::ToMTLPixelFormat(desc.ColorFormat));
    descriptor->setDepthTextureFormat(MetalMappings::ToMTLPixelFormat(desc.DepthFormat));
    descriptor->setMotionTextureFormat(MetalMappings::ToMTLPixelFormat(desc.MotionFormat));
    descriptor->setOutputTextureFormat(MetalMappings::ToMTLPixelFormat(desc.OutputFormat));
    descriptor->setInputWidth(desc.InputWidth);
    descriptor->setInputHeight(desc.InputHeight);
    descriptor->setOutputWidth(desc.OutputWidth);
    descriptor->setOutputHeight(desc.OutputHeight);
    if (desc.ReactiveMaskFormat != TextureFormat::Unknown)
    {
        descriptor->setReactiveMaskTextureEnabled(true);
        descriptor->setReactiveMaskTextureFormat(MetalMappings::ToMTLPixelFormat(desc.ReactiveMaskFormat));
    }
    return descriptor;
}

} // namespace

std::unique_ptr<MetalTemporalUpscaler> MetalTemporalUpscaler::Create(MetalDevice& device,
                                                                     const TemporalUpscalerDesc& desc)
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
        if (compiler == nullptr || !MTLFX::TemporalScalerDescriptor::supportsMetal4FX(mtlDevice))
            return nullptr;

        MTLFX::TemporalScalerDescriptor* descriptor = MakeDescriptor(desc);
        NS::SharedPtr<MTL4FX::TemporalScaler> scaler =
            NS::TransferPtr(descriptor->newTemporalScaler(mtlDevice, compiler));
        descriptor->release();
        if (!scaler)
        {
            Logger::Log::Warning("MetalTemporalUpscaler: MetalFX 4 cannot upscale {}x{} to {}x{}; the engine's "
                                 "temporal resolve upscales instead",
                                 desc.InputWidth, desc.InputHeight, desc.OutputWidth, desc.OutputHeight);
            return nullptr;
        }
        return std::make_unique<MetalTemporalUpscaler>(device, desc, std::move(scaler));
    }

    if (!MTLFX::TemporalScalerDescriptor::supportsDevice(mtlDevice))
        return nullptr;

    MTLFX::TemporalScalerDescriptor* descriptor = MakeDescriptor(desc);
    NS::SharedPtr<MTLFX::TemporalScaler> scaler = NS::TransferPtr(descriptor->newTemporalScaler(mtlDevice));
    descriptor->release();
    if (!scaler)
    {
        Logger::Log::Warning("MetalTemporalUpscaler: MetalFX cannot upscale {}x{} to {}x{}; the engine's "
                             "temporal resolve upscales instead",
                             desc.InputWidth, desc.InputHeight, desc.OutputWidth, desc.OutputHeight);
        return nullptr;
    }
    return std::make_unique<MetalTemporalUpscaler>(device, desc, std::move(scaler));
}

MetalTemporalUpscaler::MetalTemporalUpscaler(MetalDevice& device, const TemporalUpscalerDesc& desc,
                                             NS::SharedPtr<MTLFX::TemporalScaler> scaler)
    : m_Device(device), m_Desc(desc), m_Scaler3(std::move(scaler))
{
}

MetalTemporalUpscaler::MetalTemporalUpscaler(MetalDevice& device, const TemporalUpscalerDesc& desc,
                                             NS::SharedPtr<MTL4FX::TemporalScaler> scaler)
    : m_Device(device), m_Desc(desc), m_Scaler4(std::move(scaler))
{
}

MetalTemporalUpscaler::~MetalTemporalUpscaler()
{
    // A command buffer still in flight can use the scaler: the device releases it with that frame.
    if (m_Scaler3)
        m_Device.DeferRelease(m_Scaler3->retain());
    if (m_Scaler4)
        m_Device.DeferRelease(m_Scaler4->retain());
}

bool MetalTemporalUpscaler::Encode(CommandList& cmd, const TemporalUpscalerFrame& frame)
{
    MTLFX::TemporalScalerBase* base = m_Scaler4 ? static_cast<MTLFX::TemporalScalerBase*>(m_Scaler4.get())
                                                : static_cast<MTLFX::TemporalScalerBase*>(m_Scaler3.get());
    if (base == nullptr)
        return false;

    MetalTexture* color = m_Device.GetMetalTexture(frame.Color);
    MetalTexture* depth = m_Device.GetMetalTexture(frame.Depth);
    MetalTexture* motion = m_Device.GetMetalTexture(frame.Motion);
    MetalTexture* output = m_Device.GetMetalTexture(frame.Output);
    if (color == nullptr || depth == nullptr || motion == nullptr || output == nullptr)
        return false;

    MetalTexture* exposure = frame.Exposure.IsValid() ? m_Device.GetMetalTexture(frame.Exposure) : nullptr;
    if (frame.Exposure.IsValid() && exposure == nullptr)
        return false;

    MetalTexture* reactive = (m_Desc.ReactiveMaskFormat != TextureFormat::Unknown && frame.ReactiveMask.IsValid())
                                 ? m_Device.GetMetalTexture(frame.ReactiveMask)
                                 : nullptr;
    if (m_Desc.ReactiveMaskFormat != TextureFormat::Unknown && frame.ReactiveMask.IsValid() && reactive == nullptr)
        return false;

    if (!HasMetalTextureUsage(color->texture, base->colorTextureUsage()) ||
        !HasMetalTextureUsage(depth->texture, base->depthTextureUsage()) ||
        !HasMetalTextureUsage(motion->texture, base->motionTextureUsage()) ||
        !HasMetalTextureUsage(output->texture, base->outputTextureUsage()) ||
        (reactive != nullptr && !HasMetalTextureUsage(reactive->texture, base->reactiveTextureUsage())))
    {
        if (!m_WarnedUsage)
        {
            m_WarnedUsage = true;
            Logger::Log::Error("MetalTemporalUpscaler: a texture lacks a usage MetalFX requires (output "
                               "needs usage {:#x}, has {:#x}); the frame is not upscaled",
                               static_cast<uint64_t>(base->outputTextureUsage()),
                               static_cast<uint64_t>(output->texture->usage()));
        }
        return false;
    }

    base->setColorTexture(color->texture);
    base->setDepthTexture(depth->texture);
    base->setMotionTexture(motion->texture);
    base->setOutputTexture(output->texture);
    base->setExposureTexture(exposure != nullptr ? exposure->texture : nullptr);
    if (m_Desc.ReactiveMaskFormat != TextureFormat::Unknown)
        base->setReactiveMaskTexture(reactive != nullptr ? reactive->texture : nullptr);
    base->setJitterOffsetX(frame.JitterX);
    base->setJitterOffsetY(frame.JitterY);
    base->setMotionVectorScaleX(frame.MotionScaleX);
    base->setMotionVectorScaleY(frame.MotionScaleY);
    base->setPreExposure(frame.PreExposure);
    base->setReset(frame.Reset);
    base->setDepthReversed(true);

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
