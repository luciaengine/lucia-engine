#pragma once

#include "Rendering/Core/SpatialUpscaler.h"

#include <Foundation/NSSharedPtr.hpp>

namespace MTLFX
{
class SpatialScaler;
} // namespace MTLFX

namespace MTL4FX
{
class SpatialScaler;
} // namespace MTL4FX

namespace GameEngine::Rendering
{

class MetalDevice;

// The MetalFX spatial scaler of one view, supporting both Metal 3 (MTLFX::SpatialScaler) and
// Metal 4 (MTL4FX::SpatialScaler). The scaler is released through the device's frame-deferred
// release, after the GPU work that uses it completes.
class MetalSpatialUpscaler final : public ISpatialUpscaler
{
  public:
    // Null when MetalFX cannot make a scaler of @p desc on this device.
    static std::unique_ptr<MetalSpatialUpscaler> Create(MetalDevice& device, const SpatialUpscalerDesc& desc);

    MetalSpatialUpscaler(MetalDevice& device, const SpatialUpscalerDesc& desc,
                         NS::SharedPtr<MTLFX::SpatialScaler> scaler);
    MetalSpatialUpscaler(MetalDevice& device, const SpatialUpscalerDesc& desc,
                         NS::SharedPtr<MTL4FX::SpatialScaler> scaler);
    ~MetalSpatialUpscaler() override;

    const SpatialUpscalerDesc& GetDesc() const override { return m_Desc; }
    bool Encode(CommandList& cmd, const SpatialUpscalerFrame& frame) override;

  private:
    MetalDevice& m_Device;
    SpatialUpscalerDesc m_Desc;
    NS::SharedPtr<MTLFX::SpatialScaler> m_Scaler3;
    NS::SharedPtr<MTL4FX::SpatialScaler> m_Scaler4;
    bool m_WarnedUsage = false;
};

} // namespace GameEngine::Rendering
