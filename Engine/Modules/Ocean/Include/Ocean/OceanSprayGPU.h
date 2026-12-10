#pragma once
#include "Components/Rendering/Ocean.h"
#include "Mathematics/Vector3.h"
#include "Ocean/OceanFrameStamp.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Types/FlatMap.h"
#include "Types/ScopedSubscription.h"
#include <string>
#include <memory>
namespace GameEngine::Engine::Renderer
{
class ViewRegistry;
}
namespace GameEngine::Engine::Renderer::Pipeline
{
struct ViewDeclare;
}
namespace GameEngine::Rendering::RenderGraph
{
class RGFrame;
class RGPrepareContext;
class RGContext;
}
namespace GameEngine::Ocean
{
class OceanRenderFeature;
class OceanSprayGPU
{
  public:
    OceanSprayGPU();
    ~OceanSprayGPU();
    void SetSettings(const Components::OceanSurface &surface, float windSpeed, float windDegrees);
    bool Enabled() const
    {
        return m_Surface.Spray;
    }
    void RebaseOrigin(float x, float y, float z)
    {
        m_Origin[0] += x;
        m_Origin[1] += y;
        m_Origin[2] += z;
    }
    /// Render-thread declaration retains a frame-owned history lease until graph retirement.
    bool DeclareForView(Engine::Renderer::Pipeline::ViewDeclare &d, OceanRenderFeature &ocean);
    /// Render-thread retirement clears borrowed plans while retaining submitted history.
    void ForgetFrame(const Rendering::RenderGraph::RGFrame& frame);

  private:
    friend struct OceanSprayGPUTestAccess;
    bool Initialize(Rendering::IDevice *device);
    struct History;
    struct FramePlan;
    // The view's history, made on first use. The first history registers ReleaseView with `views`.
    History &HistoryForView(Engine::Renderer::ViewRegistry &views, Rendering::ViewId view);
    // Frees the released view's history (ViewRegistry::RegisterViewReleased).
    void ReleaseView(Rendering::ViewId view);
    bool IsCurrentPlan(Rendering::ViewId view, const FramePlan& plan) const;
    bool PrepareSimulation(Rendering::ViewId view, FramePlan& plan,
                           Rendering::RenderGraph::RGPrepareContext& ctx) const;
    bool PrepareCull(Rendering::ViewId view, FramePlan& plan,
                     Rendering::RenderGraph::RGPrepareContext& ctx) const;
    bool PrepareDraw(Rendering::ViewId view, FramePlan& plan,
                     Rendering::RenderGraph::RGPrepareContext& ctx) const;
    void RecordSimulation(Rendering::ViewId view, FramePlan& plan, Rendering::RenderGraph::RGContext& ctx);
    void RecordCull(Rendering::ViewId view, FramePlan& plan, Rendering::RenderGraph::RGContext& ctx);
    void RecordDraw(Rendering::ViewId view, FramePlan& plan, Rendering::RenderGraph::RGContext& ctx);
    Rendering::IDevice *m_Device = nullptr;
    Components::OceanSurface m_Surface{};
    float m_WindSpeed = 0, m_WindDegrees = 0;
    Mathematics::Vector3 m_Origin{};
    Rendering::SamplerHandle m_Sampler{};
    bool m_LoadFailed = false;
    Rendering::ComputePipelineId m_Simulate{}, m_Cull{};
    Rendering::GraphicsPipelineId m_Draw{};
    Rendering::DescriptorSetLayoutDesc m_SimLayout{}, m_CullLayout{}, m_DrawLayout{}, m_OceanLayout{};
    FlatMap<Rendering::ViewId, std::shared_ptr<History>> m_History;
    // Erases a view's history when the view is released; made at the first history.
    ScopedSubscription m_ViewReleased;
};
} // namespace GameEngine::Ocean
