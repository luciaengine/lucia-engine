#pragma once

#include "Engine/Rendering/IRenderFeature.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/FrameInterpolator.h"
#include "Types/FlatMap.h"

#include <cstdint>
#include <memory>
#include <string>

namespace GameEngine::Engine::Renderer
{

/// View-scoped optical frame interpolation feature backed by IDevice::CreateFrameInterpolator
/// (MTLFXFrameInterpolator on Apple GPUs).
class FrameInterpolationFeature final : public IRenderFeature
{
  public:
    FrameInterpolationFeature() = default;
    ~FrameInterpolationFeature() override = default;

    void OnDeviceRebuilt(Rendering::IDevice* device) override;

    Rendering::RenderGraph::RGTexture DeclareForView(
        Pipeline::ViewDeclare& d,
        Rendering::RenderGraph::RGTexture inputColor,
        const std::string& outputKey);

  private:
    struct ViewInterpolator
    {
        Rendering::FrameInterpolatorDesc Desc{};
        std::shared_ptr<Rendering::IFrameInterpolator> Interpolator;
        uint64_t LastFrameIndex = 0;
        bool Failed = false;
        bool HasHistory = false;
    };

    std::shared_ptr<ViewInterpolator> AcquireInterpolator(
        Rendering::IDevice& device,
        uint32_t viewId,
        const Rendering::FrameInterpolatorDesc& desc);

    Rendering::IDevice* m_Device = nullptr;
    FlatMap<uint32_t, std::shared_ptr<ViewInterpolator>> m_ViewInterpolators;
    Rendering::FrameInterpolatorDesc m_RefusedDesc{};
    bool m_HasRefusedDesc = false;
};

} // namespace GameEngine::Engine::Renderer
