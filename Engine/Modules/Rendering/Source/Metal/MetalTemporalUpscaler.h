#pragma once

#include "Rendering/Core/TemporalUpscaler.h"

#include <Foundation/NSSharedPtr.hpp>

namespace MTLFX
{
class TemporalScaler;
} // namespace MTLFX

namespace MTL4FX
{
class TemporalScaler;
} // namespace MTL4FX

namespace GameEngine::Rendering
{

class MetalDevice;

// The MetalFX temporal scaler of one view, supporting both Metal 3 (MTLFX::TemporalScaler) and
// Metal 4 (MTL4FX::TemporalScaler). The scaler is released through the device's frame-deferred
// release, after the GPU work that uses it completes.
class MetalTemporalUpscaler final : public ITemporalUpscaler
{
  public:
    // Null when MetalFX cannot make a scaler of @p desc on this device.
    static std::unique_ptr<MetalTemporalUpscaler> Create(MetalDevice& device, const TemporalUpscalerDesc& desc);

    MetalTemporalUpscaler(MetalDevice& device, const TemporalUpscalerDesc& desc,
                          NS::SharedPtr<MTLFX::TemporalScaler> scaler);
    MetalTemporalUpscaler(MetalDevice& device, const TemporalUpscalerDesc& desc,
                          NS::SharedPtr<MTL4FX::TemporalScaler> scaler);
    ~MetalTemporalUpscaler() override;

    const TemporalUpscalerDesc& GetDesc() const override { return m_Desc; }
    bool Encode(CommandList& cmd, const TemporalUpscalerFrame& frame) override;

  private:
    MetalDevice& m_Device;
    TemporalUpscalerDesc m_Desc;
    NS::SharedPtr<MTLFX::TemporalScaler> m_Scaler3;
    NS::SharedPtr<MTL4FX::TemporalScaler> m_Scaler4;
    bool m_WarnedUsage = false;
};

} // namespace GameEngine::Rendering
