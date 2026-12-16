#pragma once

#include "Rendering/Core/TemporalDenoisedUpscaler.h"

#include <Foundation/NSSharedPtr.hpp>

namespace MTLFX
{
class TemporalDenoisedScaler;
} // namespace MTLFX

namespace MTL4FX
{
class TemporalDenoisedScaler;
} // namespace MTL4FX

namespace GameEngine::Rendering
{

class MetalDevice;

/// MetalFX hardware-accelerated temporal denoiser + upscaler supporting both Metal 3
/// (MTLFX::TemporalDenoisedScaler) and Metal 4 (MTL4FX::TemporalDenoisedScaler).
class MetalDenoisedUpscaler final : public ITemporalDenoisedUpscaler
{
  public:
    static std::unique_ptr<MetalDenoisedUpscaler> Create(MetalDevice& device,
                                                         const TemporalDenoisedUpscalerDesc& desc);

    MetalDenoisedUpscaler(MetalDevice& device, const TemporalDenoisedUpscalerDesc& desc,
                          NS::SharedPtr<MTLFX::TemporalDenoisedScaler> scaler);
    MetalDenoisedUpscaler(MetalDevice& device, const TemporalDenoisedUpscalerDesc& desc,
                          NS::SharedPtr<MTL4FX::TemporalDenoisedScaler> scaler);
    ~MetalDenoisedUpscaler() override;

    const TemporalDenoisedUpscalerDesc& GetDesc() const override { return m_Desc; }
    bool Encode(CommandList& cmd, const TemporalDenoisedUpscalerFrame& frame) override;

  private:
    MetalDevice& m_Device;
    TemporalDenoisedUpscalerDesc m_Desc;
    NS::SharedPtr<MTLFX::TemporalDenoisedScaler> m_Scaler3;
    NS::SharedPtr<MTL4FX::TemporalDenoisedScaler> m_Scaler4;
    bool m_WarnedUsage = false;
};

} // namespace GameEngine::Rendering
