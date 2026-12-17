#pragma once

#include "Ocean/OceanCascadeArray.h"
#include "Ocean/OceanInputDrawSource.h"
#include "Ocean/OceanSettingsAsset.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGFrameStamp.h"
#include "Types/FlatMap.h"
#include "Types/ScopedSubscription.h"
#include <memory>
#include <vector>

namespace GameEngine::Engine::Renderer::Pipeline
{
struct ViewDeclare;
}
namespace GameEngine::Rendering::RenderGraph
{
class RGPrepareContext;
class RGContext;
}
namespace GameEngine::Ocean
{
// Per-view histories: each engine view has its own directional shadow camera.
struct alignas(16) OceanShadowSamplingGPU
{
    OceanCascadeLayoutGPU Layout{};
    Mathematics::Vector4 Channels; // hard scale, soft scale, available, pad
};

class OceanShadowSim
{
  public:
    OceanShadowSim();
    ~OceanShadowSim();
    void SetSettings(const OceanShadowSettings &settings)
    {
        m_Settings = settings;
    }
    bool IsEnabled() const
    {
        return m_Settings.Enabled;
    }
    void RequestPipelineAhead(Rendering::IDevice &device);
    void SetInputs(std::vector<OceanInputDrawPacket> inputs)
    {
        m_Inputs = std::move(inputs);
    }
    void SetSurfaceInputs(Rendering::TextureHandle displacement, Rendering::SamplerHandle displacementSampler,
                          const Rendering::RenderGraph::RGTexture& displacementRG,
                          float weight, float maxVerticalDisplacement, uint32 fftCascadeCount,
                          Rendering::TextureHandle seabedDepth, Rendering::SamplerHandle seabedSampler,
                          const Rendering::RenderGraph::RGTexture& seabedRG,
                          const OceanCascadeLayoutGPU& seabedLayout, bool seabedAvailable);
    // Each view's history snaps to the view's exact eye in the frame of the view's own sector X and Z.
    // `anchor` is the frame of the inputs (SetInputs).
    /// Render-thread declaration retains a frame-owned history lease until graph retirement.
    bool DeclareForView(Engine::Renderer::Pipeline::ViewDeclare &d, const OceanParamsGPU &params,
                        const OceanAnchor &anchor);
    // Sampling is available only to the graph that declared this view.
    bool FillSampling(Rendering::ViewId view, const Rendering::RenderGraph::RGFrame& frame,
                      OceanShadowSamplingGPU &out) const;
    // The no-frame accessor exposes recorded history; the owner sees its planned output.
    Rendering::TextureHandle GetTexture(Rendering::ViewId view) const;
    Rendering::TextureHandle GetTexture(Rendering::ViewId view,
                                        const Rendering::RenderGraph::RGFrame& frame) const;
    /// Render-thread retirement clears borrowed plans while retaining submitted history.
    void ForgetFrame(const Rendering::RenderGraph::RGFrame& frame);
    Rendering::SamplerHandle GetSampler() const
    {
        return m_Sampler;
    }
    Rendering::RenderGraph::RGTexture ImportRG(Rendering::RenderGraph::RGFrame &frame,
                                               Rendering::ViewId view) const;

  private:
    struct History;
    struct FramePlan;
    const FramePlan* FindPlan(Rendering::ViewId view, const Rendering::RenderGraph::RGFrame& frame) const;
    bool IsCurrentPlan(Rendering::ViewId view, const FramePlan& plan) const;
    bool Prepare(Rendering::ViewId view, FramePlan& plan, Rendering::RenderGraph::RGPrepareContext& ctx) const;
    void Record(Rendering::ViewId view, FramePlan& plan, Rendering::RenderGraph::RGContext& ctx);
    bool Initialize(Rendering::IDevice *device);
    // Frees the released view's history (ViewRegistry::RegisterViewReleased).
    void ReleaseView(Rendering::ViewId view);
    Rendering::IDevice *m_Device = nullptr;
    Rendering::ComputePipelineId m_Pipeline{};
    Rendering::DescriptorSetLayoutDesc m_Layout{};
    Rendering::SamplerHandle m_Sampler{};
    bool m_LoadFailed = false;
    OceanShadowSettings m_Settings{};
    std::vector<OceanInputDrawPacket> m_Inputs;
    Rendering::TextureHandle m_Displacement{};
    Rendering::SamplerHandle m_DisplacementSampler{};
    Rendering::RenderGraph::RGTexture m_DisplacementRG{};
    float m_WaveWeight = 1.0f;
    float m_MaxVerticalDisplacement = 10.0f;
    uint32 m_FFTCascadeCount = 0u;
    Rendering::TextureHandle m_SeabedDepth{};
    Rendering::SamplerHandle m_SeabedSampler{};
    Rendering::RenderGraph::RGTexture m_SeabedRG{};
    OceanCascadeLayoutGPU m_SeabedLayout{};
    bool m_SeabedAvailable = false;
    FlatMap<Rendering::ViewId, std::shared_ptr<History>> m_Histories;
    // Erases a view's history when the view is released; made at the first history.
    ScopedSubscription m_ViewReleased;
};
} // namespace GameEngine::Ocean
