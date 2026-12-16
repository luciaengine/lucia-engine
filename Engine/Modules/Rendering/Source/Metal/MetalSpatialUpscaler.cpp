#include "MetalSpatialUpscaler.h"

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

MTLFX::SpatialScalerColorProcessingMode ToMetalFXColorMode(SpatialUpscalerColorMode mode)
{
    switch (mode)
    {
    case SpatialUpscalerColorMode::Perceptual:
        return MTLFX::SpatialScalerColorProcessingModePerceptual;
    case SpatialUpscalerColorMode::Linear:
        return MTLFX::SpatialScalerColorProcessingModeLinear;
    case SpatialUpscalerColorMode::HDR:
    default:
        return MTLFX::SpatialScalerColorProcessingModeHDR;
    }
}

MTLFX::SpatialScalerDescriptor* MakeDescriptor(const SpatialUpscalerDesc& desc)
{
    MTLFX::SpatialScalerDescriptor* descriptor = MTLFX::SpatialScalerDescriptor::alloc()->init();
    descriptor->setColorTextureFormat(MetalMappings::ToMTLPixelFormat(desc.ColorFormat));
    descriptor->setOutputTextureFormat(MetalMappings::ToMTLPixelFormat(desc.OutputFormat));
    descriptor->setInputWidth(desc.InputWidth);
    descriptor->setInputHeight(desc.InputHeight);
    descriptor->setOutputWidth(desc.OutputWidth);
    descriptor->setOutputHeight(desc.OutputHeight);
    descriptor->setColorProcessingMode(ToMetalFXColorMode(desc.ColorMode));
    return descriptor;
}

} // namespace

std::unique_ptr<MetalSpatialUpscaler> MetalSpatialUpscaler::Create(MetalDevice& device, const SpatialUpscalerDesc& desc)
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
        if (compiler == nullptr || !MTLFX::SpatialScalerDescriptor::supportsMetal4FX(mtlDevice))
            return nullptr;

        MTLFX::SpatialScalerDescriptor* descriptor = MakeDescriptor(desc);
        NS::SharedPtr<MTL4FX::SpatialScaler> scaler =
            NS::TransferPtr(descriptor->newSpatialScaler(mtlDevice, compiler));
        descriptor->release();
        if (!scaler)
        {
            Logger::Log::Warning("MetalSpatialUpscaler: MetalFX 4 cannot upscale {}x{} to {}x{}; the engine's "
                                 "spatial shader upscales instead",
                                 desc.InputWidth, desc.InputHeight, desc.OutputWidth, desc.OutputHeight);
            return nullptr;
        }
        return std::make_unique<MetalSpatialUpscaler>(device, desc, std::move(scaler));
    }

    if (!MTLFX::SpatialScalerDescriptor::supportsDevice(mtlDevice))
        return nullptr;

    MTLFX::SpatialScalerDescriptor* descriptor = MakeDescriptor(desc);
    NS::SharedPtr<MTLFX::SpatialScaler> scaler = NS::TransferPtr(descriptor->newSpatialScaler(mtlDevice));
    descriptor->release();
    if (!scaler)
    {
        Logger::Log::Warning("MetalSpatialUpscaler: MetalFX cannot upscale {}x{} to {}x{}; the engine's "
                             "spatial shader upscales instead",
                             desc.InputWidth, desc.InputHeight, desc.OutputWidth, desc.OutputHeight);
        return nullptr;
    }
    return std::make_unique<MetalSpatialUpscaler>(device, desc, std::move(scaler));
}

MetalSpatialUpscaler::MetalSpatialUpscaler(MetalDevice& device, const SpatialUpscalerDesc& desc,
                                           NS::SharedPtr<MTLFX::SpatialScaler> scaler)
    : m_Device(device), m_Desc(desc), m_Scaler3(std::move(scaler))
{
}

MetalSpatialUpscaler::MetalSpatialUpscaler(MetalDevice& device, const SpatialUpscalerDesc& desc,
                                           NS::SharedPtr<MTL4FX::SpatialScaler> scaler)
    : m_Device(device), m_Desc(desc), m_Scaler4(std::move(scaler))
{
}

MetalSpatialUpscaler::~MetalSpatialUpscaler()
{
    if (m_Scaler3)
        m_Device.DeferRelease(m_Scaler3->retain());
    if (m_Scaler4)
        m_Device.DeferRelease(m_Scaler4->retain());
}

bool MetalSpatialUpscaler::Encode(CommandList& cmd, const SpatialUpscalerFrame& frame)
{
    MTLFX::SpatialScalerBase* base = m_Scaler4 ? static_cast<MTLFX::SpatialScalerBase*>(m_Scaler4.get())
                                               : static_cast<MTLFX::SpatialScalerBase*>(m_Scaler3.get());
    if (base == nullptr)
        return false;

    MetalTexture* color = m_Device.GetMetalTexture(frame.Color);
    MetalTexture* output = m_Device.GetMetalTexture(frame.Output);
    if (color == nullptr || output == nullptr)
        return false;

    if (!HasMetalTextureUsage(color->texture, base->colorTextureUsage()) ||
        !HasMetalTextureUsage(output->texture, base->outputTextureUsage()))
    {
        if (!m_WarnedUsage)
        {
            m_WarnedUsage = true;
            Logger::Log::Error("MetalSpatialUpscaler: a texture lacks a usage MetalFX requires (color needs {:#x} "
                               "has {:#x}, output needs {:#x} has {:#x}); the frame is not upscaled",
                               static_cast<uint64_t>(base->colorTextureUsage()),
                               static_cast<uint64_t>(color->texture->usage()),
                               static_cast<uint64_t>(base->outputTextureUsage()),
                               static_cast<uint64_t>(output->texture->usage()));
        }
        return false;
    }

    base->setColorTexture(color->texture);
    base->setOutputTexture(output->texture);
    base->setInputContentWidth(m_Desc.InputWidth);
    base->setInputContentHeight(m_Desc.InputHeight);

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
