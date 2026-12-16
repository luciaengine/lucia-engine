#pragma once

#include "Engine/Rendering/ClusterLOD/ClusterLODSoftwareRaster.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"

#include <memory>
#include <string>

namespace GameEngine::Rendering
{
class IDevice;
} // namespace GameEngine::Rendering

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

/// Per-view RenderGraph node wiring GPU ClusterLOD DAG traversal, two-phase frustum/HZB
/// SW/HW culling, SW compute rasterization, and visibility attribute resolve
/// (`ClusterLODDepth`, `ClusterLODNormalUv`) for worlds using `ClusterLODFeature`.
class ClusterLODSoftwareRasterNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "ClusterLODSoftwareRaster"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void DeclareForView(ViewDeclare& d) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;

  private:
    bool EnsureRasterizer(Rendering::IDevice& device);

    std::string m_Id;
    std::string m_HzbRef = Names::View::HZB;
    std::string m_DepthOutRef = "ClusterLODDepth";
    std::string m_NormalUvOutRef = "ClusterLODNormalUv";
    float m_ErrorThresholdPx = 1.5f;
    float m_SwMaxDiameterPx = kClusterLODSoftwareMaxDiameterPx;

    Rendering::IDevice* m_Device = nullptr;
    ClusterLODSoftwareRasterizer m_Rasterizer;
    bool m_Attempted = false;
    bool m_Ready = false;
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
