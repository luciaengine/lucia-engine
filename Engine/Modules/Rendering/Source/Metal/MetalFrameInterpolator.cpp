#include "MetalFrameInterpolator.h"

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

MTLFX::FrameInterpolatorDescriptor* MakeDescriptor(const FrameInterpolatorDesc& desc)
{
    MTLFX::FrameInterpolatorDescriptor* descriptor = MTLFX::FrameInterpolatorDescriptor::alloc()->init();
    descriptor->setColorTextureFormat(MetalMappings::ToMTLPixelFormat(desc.ColorFormat));
    descriptor->setOutputTextureFormat(MetalMappings::ToMTLPixelFormat(desc.OutputFormat));
    descriptor->setDepthTextureFormat(MetalMappings::ToMTLPixelFormat(desc.DepthFormat));
    descriptor->setMotionTextureFormat(MetalMappings::ToMTLPixelFormat(desc.MotionFormat));
    descriptor->setInputWidth(desc.InputWidth);
    descriptor->setInputHeight(desc.InputHeight);
    descriptor->setOutputWidth(desc.OutputWidth);
    descriptor->setOutputHeight(desc.OutputHeight);
    if (desc.UiFormat != TextureFormat::Unknown)
        descriptor->setUITextureFormat(MetalMappings::ToMTLPixelFormat(desc.UiFormat));
    return descriptor;
}

} // namespace

std::unique_ptr<MetalFrameInterpolator> MetalFrameInterpolator::Create(MetalDevice& device,
                                                                       const FrameInterpolatorDesc& desc)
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
        if (compiler == nullptr || !MTLFX::FrameInterpolatorDescriptor::supportsMetal4FX(mtlDevice))
            return nullptr;

        MTLFX::FrameInterpolatorDescriptor* descriptor = MakeDescriptor(desc);
        NS::SharedPtr<MTL4FX::FrameInterpolator> interpolator =
            NS::TransferPtr(descriptor->newFrameInterpolator(mtlDevice, compiler));
        descriptor->release();
        if (!interpolator)
        {
            Logger::Log::Warning("MetalFrameInterpolator: MetalFX 4 cannot create interpolator {}x{} -> {}x{}",
                                 desc.InputWidth, desc.InputHeight, desc.OutputWidth, desc.OutputHeight);
            return nullptr;
        }
        return std::make_unique<MetalFrameInterpolator>(device, desc, std::move(interpolator));
    }

    if (!MTLFX::FrameInterpolatorDescriptor::supportsDevice(mtlDevice))
        return nullptr;

    MTLFX::FrameInterpolatorDescriptor* descriptor = MakeDescriptor(desc);
    NS::SharedPtr<MTLFX::FrameInterpolator> interpolator =
        NS::TransferPtr(descriptor->newFrameInterpolator(mtlDevice));
    descriptor->release();
    if (!interpolator)
    {
        Logger::Log::Warning("MetalFrameInterpolator: MetalFX 3 cannot create interpolator {}x{} -> {}x{}",
                             desc.InputWidth, desc.InputHeight, desc.OutputWidth, desc.OutputHeight);
        return nullptr;
    }
    return std::make_unique<MetalFrameInterpolator>(device, desc, std::move(interpolator));
}

MetalFrameInterpolator::MetalFrameInterpolator(MetalDevice& device, const FrameInterpolatorDesc& desc,
                                               NS::SharedPtr<MTLFX::FrameInterpolator> interpolator)
    : m_Device(device), m_Desc(desc), m_Interpolator3(std::move(interpolator))
{
}

MetalFrameInterpolator::MetalFrameInterpolator(MetalDevice& device, const FrameInterpolatorDesc& desc,
                                               NS::SharedPtr<MTL4FX::FrameInterpolator> interpolator)
    : m_Device(device), m_Desc(desc), m_Interpolator4(std::move(interpolator))
{
}

MetalFrameInterpolator::~MetalFrameInterpolator()
{
    if (m_Interpolator3)
        m_Device.DeferRelease(m_Interpolator3->retain());
    if (m_Interpolator4)
        m_Device.DeferRelease(m_Interpolator4->retain());
}

bool MetalFrameInterpolator::Encode(CommandList& cmd, const FrameInterpolatorFrame& frame)
{
    MTLFX::FrameInterpolatorBase* base = m_Interpolator4
                                             ? static_cast<MTLFX::FrameInterpolatorBase*>(m_Interpolator4.get())
                                             : static_cast<MTLFX::FrameInterpolatorBase*>(m_Interpolator3.get());
    if (base == nullptr)
        return false;

    MetalTexture* color = m_Device.GetMetalTexture(frame.Color);
    MetalTexture* prevColor = m_Device.GetMetalTexture(frame.PrevColor);
    MetalTexture* depth = m_Device.GetMetalTexture(frame.Depth);
    MetalTexture* motion = m_Device.GetMetalTexture(frame.Motion);
    MetalTexture* output = m_Device.GetMetalTexture(frame.Output);
    if (color == nullptr || prevColor == nullptr || depth == nullptr || motion == nullptr || output == nullptr)
        return false;

    MetalTexture* ui = (m_Desc.UiFormat != TextureFormat::Unknown && frame.UiTexture.IsValid())
                           ? m_Device.GetMetalTexture(frame.UiTexture)
                           : nullptr;
    if (m_Desc.UiFormat != TextureFormat::Unknown && frame.UiTexture.IsValid() && ui == nullptr)
        return false;

    const bool validUsage =
        HasMetalTextureUsage(color->texture, base->colorTextureUsage()) &&
        HasMetalTextureUsage(prevColor->texture, base->colorTextureUsage()) &&
        HasMetalTextureUsage(depth->texture, base->depthTextureUsage()) &&
        HasMetalTextureUsage(motion->texture, base->motionTextureUsage()) &&
        HasMetalTextureUsage(output->texture, base->outputTextureUsage()) &&
        (ui == nullptr || HasMetalTextureUsage(ui->texture, base->uiTextureUsage()));

    if (!validUsage)
    {
        if (!m_WarnedUsage)
        {
            m_WarnedUsage = true;
            Logger::Log::Error(
                "MetalFrameInterpolator: texture lacks required MetalFX usage (output needs {:#x}, has {:#x})",
                static_cast<uint64_t>(base->outputTextureUsage()),
                static_cast<uint64_t>(output->texture->usage()));
        }
        return false;
    }

    base->setColorTexture(color->texture);
    base->setPrevColorTexture(prevColor->texture);
    base->setDepthTexture(depth->texture);
    base->setMotionTexture(motion->texture);
    base->setOutputTexture(output->texture);
    if (m_Desc.UiFormat != TextureFormat::Unknown)
        base->setUITexture(ui != nullptr ? ui->texture : nullptr);
    base->setDeltaTime(frame.DeltaTime);
    base->setNearPlane(frame.NearPlane);
    base->setFarPlane(frame.FarPlane);
    base->setFieldOfView(frame.FieldOfViewRadians);
    base->setAspectRatio(frame.AspectRatio);
    base->setJitterOffsetX(frame.JitterX);
    base->setJitterOffsetY(frame.JitterY);
    base->setMotionVectorScaleX(frame.MotionScaleX);
    base->setMotionVectorScaleY(frame.MotionScaleY);
    base->setIsUITextureComposited(frame.IsUiComposited);
    base->setShouldResetHistory(frame.Reset);
    base->setDepthReversed(frame.DepthReversed);

    if (m_Interpolator4)
    {
        auto& list4 = static_cast<Metal4CommandList&>(cmd);
        MTL4::CommandBuffer* commandBuffer = list4.BeginExternalEncoding();
        if (commandBuffer == nullptr)
            return false;
        m_Interpolator4->encodeToCommandBuffer(commandBuffer);
        list4.EndExternalEncoding();
        return true;
    }

    MTL::CommandBuffer* commandBuffer = static_cast<MetalCommandList&>(cmd).CommandBufferForExternalEncoding();
    if (commandBuffer == nullptr)
        return false;
    m_Interpolator3->encodeToCommandBuffer(commandBuffer);
    return true;
}

} // namespace GameEngine::Rendering
