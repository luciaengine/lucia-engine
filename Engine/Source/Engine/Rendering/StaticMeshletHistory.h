#pragma once

#include "Engine/Rendering/IRenderFeature.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Core/RenderGraph/PerViewReadbackRings.h"

#include <array>
#include <functional>
#include <unordered_map>

namespace GameEngine::Engine::Renderer
{
struct PassBindingContext;

struct TemporalMeshletFrame
{
    Rendering::RenderGraph::RGBuffer Previous, Current, Statistics;
    Rendering::RenderGraph::RGTexture Pyramid;
    uint32_t PreviousEpoch = 0, CurrentEpoch = 0;
    std::function<void(PassBindingContext&)> RecoverEarlyDraws;
};

class StaticMeshletHistory final : public IRenderFeature
{
  public:
    StaticMeshletHistory();
    ~StaticMeshletHistory() override;
    TemporalMeshletFrame* Begin(Rendering::RenderGraph::RGFrame& frame, Rendering::ViewId view,
                                const Rendering::CameraData& camera, uint32_t width, uint32_t height,
                                uint64_t geometryRevision, uint64_t releasedSlots);
    void ReadStatistics(Rendering::RenderGraph::RGFrame& frame, Rendering::ViewId view,
                        const TemporalMeshletFrame& state);
    void OnFrameSubmittedRG(Rendering::RenderGraph::RGFrame& frame, const Rendering::IDevice::GpuSyncToken& token) override;
    void OnFrameStreamRetiredRG(Rendering::RenderGraph::RGFrame& frame) override;
    void OnViewReleased(Rendering::ViewId view) override;
    void OnDeviceRebuilt(Rendering::IDevice* device) override;

  private:
    struct PreviousView
    {
        Rendering::CameraData Camera{};
        uint64_t Frame = ~0ull, GeometryRevision = 0, ReleasedSlots = 0;
        uint32_t Width = 0, Height = 0, Epoch = 0;
    };
    Rendering::IDevice* m_Device = nullptr;
    uint32_t m_Epoch = 0;
    std::unordered_map<Rendering::ViewId, PreviousView> m_Views;
    Rendering::RenderGraph::PerViewReadbackRings<uint32_t> m_Readback;
};
}
