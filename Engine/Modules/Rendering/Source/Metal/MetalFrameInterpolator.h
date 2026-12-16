#pragma once

#include "Rendering/Core/FrameInterpolator.h"

#include <Foundation/NSSharedPtr.hpp>

namespace MTLFX
{
class FrameInterpolator;
} // namespace MTLFX

namespace MTL4FX
{
class FrameInterpolator;
} // namespace MTL4FX

namespace GameEngine::Rendering
{

class MetalDevice;

/// MetalFX optical frame interpolator supporting both Metal 3 (MTLFX::FrameInterpolator)
/// and Metal 4 (MTL4FX::FrameInterpolator).
class MetalFrameInterpolator final : public IFrameInterpolator
{
  public:
    static std::unique_ptr<MetalFrameInterpolator> Create(MetalDevice& device, const FrameInterpolatorDesc& desc);

    MetalFrameInterpolator(MetalDevice& device, const FrameInterpolatorDesc& desc,
                           NS::SharedPtr<MTLFX::FrameInterpolator> interpolator);
    MetalFrameInterpolator(MetalDevice& device, const FrameInterpolatorDesc& desc,
                           NS::SharedPtr<MTL4FX::FrameInterpolator> interpolator);
    ~MetalFrameInterpolator() override;

    const FrameInterpolatorDesc& GetDesc() const override { return m_Desc; }
    bool Encode(CommandList& cmd, const FrameInterpolatorFrame& frame) override;

  private:
    MetalDevice& m_Device;
    FrameInterpolatorDesc m_Desc;
    NS::SharedPtr<MTLFX::FrameInterpolator> m_Interpolator3;
    NS::SharedPtr<MTL4FX::FrameInterpolator> m_Interpolator4;
    bool m_WarnedUsage = false;
};

} // namespace GameEngine::Rendering
