#include "MetalTemporalUpscaler.h"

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

// True when @p texture has every usage bit of @p required.
bool HasUsage(const MTL::Texture* texture, MTL::TextureUsage required)
{
    return (texture->usage() & required) == required;
}

} // namespace

std::unique_ptr<MetalTemporalUpscaler> MetalTemporalUpscaler::Create(MetalDevice& device,
                                                                     const TemporalUpscalerDesc& desc)
{
    MTL::Device* mtlDevice = device.GetMTLDevice();
    if (mtlDevice == nullptr || !MTLFX::TemporalScalerDescriptor::supportsDevice(mtlDevice))
        return nullptr;
    if (desc.InputWidth == 0 || desc.InputHeight == 0 || desc.OutputWidth == 0 || desc.OutputHeight == 0)
        return nullptr;

    MTLFX::TemporalScalerDescriptor* descriptor = MTLFX::TemporalScalerDescriptor::alloc()->init();
    descriptor->setColorTextureFormat(MetalMappings::ToMTLPixelFormat(desc.ColorFormat));
    descriptor->setDepthTextureFormat(MetalMappings::ToMTLPixelFormat(desc.DepthFormat));
    descriptor->setMotionTextureFormat(MetalMappings::ToMTLPixelFormat(desc.MotionFormat));
    descriptor->setOutputTextureFormat(MetalMappings::ToMTLPixelFormat(desc.OutputFormat));
    descriptor->setInputWidth(desc.InputWidth);
    descriptor->setInputHeight(desc.InputHeight);
    descriptor->setOutputWidth(desc.OutputWidth);
    descriptor->setOutputHeight(desc.OutputHeight);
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
    : m_Device(device), m_Desc(desc), m_Scaler(std::move(scaler))
{
}

MetalTemporalUpscaler::~MetalTemporalUpscaler()
{
    // A command buffer still in flight can use the scaler: the device releases it with that frame.
    if (m_Scaler)
        m_Device.DeferRelease(m_Scaler->retain());
}

bool MetalTemporalUpscaler::Encode(CommandList& cmd, const TemporalUpscalerFrame& frame)
{
    MetalTexture* color = m_Device.GetMetalTexture(frame.Color);
    MetalTexture* depth = m_Device.GetMetalTexture(frame.Depth);
    MetalTexture* motion = m_Device.GetMetalTexture(frame.Motion);
    MetalTexture* output = m_Device.GetMetalTexture(frame.Output);
    if (color == nullptr || depth == nullptr || motion == nullptr || output == nullptr)
        return false;
    MetalTexture* exposure = frame.Exposure.IsValid() ? m_Device.GetMetalTexture(frame.Exposure) : nullptr;
    if (frame.Exposure.IsValid() && exposure == nullptr)
        return false;

    if (!HasUsage(color->texture, m_Scaler->colorTextureUsage()) ||
        !HasUsage(depth->texture, m_Scaler->depthTextureUsage()) ||
        !HasUsage(motion->texture, m_Scaler->motionTextureUsage()) ||
        !HasUsage(output->texture, m_Scaler->outputTextureUsage()))
    {
        if (!m_WarnedUsage)
        {
            m_WarnedUsage = true;
            Logger::Log::Error("MetalTemporalUpscaler: a texture lacks a usage MetalFX requires (output "
                               "needs usage {:#x}, has {:#x}); the frame is not upscaled",
                               static_cast<uint64_t>(m_Scaler->outputTextureUsage()),
                               static_cast<uint64_t>(output->texture->usage()));
        }
        return false;
    }

    MTL::CommandBuffer* commandBuffer = static_cast<MetalCommandList&>(cmd).CommandBufferForExternalEncoding();
    if (commandBuffer == nullptr)
        return false;

    m_Scaler->setColorTexture(color->texture);
    m_Scaler->setDepthTexture(depth->texture);
    m_Scaler->setMotionTexture(motion->texture);
    m_Scaler->setOutputTexture(output->texture);
    m_Scaler->setExposureTexture(exposure != nullptr ? exposure->texture : nullptr);
    m_Scaler->setJitterOffsetX(frame.JitterX);
    m_Scaler->setJitterOffsetY(frame.JitterY);
    m_Scaler->setMotionVectorScaleX(frame.MotionScaleX);
    m_Scaler->setMotionVectorScaleY(frame.MotionScaleY);
    m_Scaler->setPreExposure(frame.PreExposure);
    m_Scaler->setReset(frame.Reset);
    m_Scaler->setDepthReversed(true);
    m_Scaler->encodeToCommandBuffer(commandBuffer);
    return true;
}

} // namespace GameEngine::Rendering
