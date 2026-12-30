#pragma once

#include "Engine/Rendering/IRenderFeature.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector3.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Passes/NextGenRenderOptions.h"

#include <cstdint>
#include <memory>

namespace GameEngine::Rendering
{
struct ShaderMeta;
}

namespace GameEngine::Engine::Renderer
{

struct NextGenDebugOverlayInputs
{
    Rendering::RenderGraph::RGTexture SceneColor{};
    Rendering::RenderGraph::RGTexture VrsRateImage{};
    Rendering::RenderGraph::RGTexture Depth{};
    Rendering::RenderGraph::RGTexture WorldPosDepth{};
    Rendering::RenderGraph::RGTexture WorldNormalRoughness{};
    Rendering::RenderGraph::RGTexture ReactiveMask{};
    Rendering::RenderGraph::RGTexture RestirDirect{};
    Rendering::RenderGraph::RGBuffer ClusterLodVisBuffer{};
    uint64_t ClusterLodVisBufferBytes = 0u;
    Rendering::RenderGraph::RGBuffer ClusterLodVisibleBuffer{};
    uint64_t ClusterLodVisibleBufferBytes = 0u;
    Mathematics::Matrix4x4 InvViewProj = Mathematics::Matrix4x4::Identity();
    Mathematics::Vector3 CameraPosRel{0.0f, 0.0f, 0.0f};
    uint32_t Width = 0u;
    uint32_t Height = 0u;
    Rendering::Passes::NextGenDebugView Mode = Rendering::Passes::NextGenDebugView::Off;
    float SplitPosition = 1.0f;
    uint32_t IsolatedInstance = 0xFFFFFFFFu;
};

/// Viewport debug visualizer rendering VRS rates, ReSTIR confidence, GI cache cells, reactive mask, or ClusterLOD IDs.
class NextGenDebugOverlayFeature final : public IRenderFeature
{
  public:
    NextGenDebugOverlayFeature();
    ~NextGenDebugOverlayFeature() override;

    void OnDeviceRebuilt(Rendering::IDevice* device) override;
    void RequestPipelinesAhead(Rendering::IDevice& device);

    Rendering::RenderGraph::RGTexture DeclarePass(
        Rendering::RenderGraph::RGFrame& frame,
        Rendering::IDevice& device,
        const NextGenDebugOverlayInputs& inputs,
        Rendering::RenderGraph::RGTexture explicitOutput = {});

    bool IsReady() const { return m_ShadersReady; }

  private:
    bool EnsureResources(Rendering::IDevice& device);
    void ResetCachedResources();

    Rendering::IDevice* m_Device = nullptr;
    bool m_LoadAttempted = false;
    bool m_ShadersReady = false;
    Rendering::ComputePipelineId m_Pipeline{};
    std::unique_ptr<Rendering::ShaderMeta> m_Meta;
    Rendering::DescriptorSetLayoutDesc m_Set0Layout{};
    Rendering::SamplerHandle m_PointSampler{};
};

} // namespace GameEngine::Engine::Renderer
