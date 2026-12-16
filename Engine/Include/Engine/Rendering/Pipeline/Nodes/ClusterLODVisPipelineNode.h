#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"

#include <string>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

/// Unified dual-path ClusterLOD Visibility-Buffer node delegating to ClusterLODVisPipelineFeature.
class ClusterLODVisPipelineNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "ClusterLODVisPipeline"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void DeclareForView(ViewDeclare& d) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;

  private:
    std::string m_Id;
    std::string m_ViewBufferKey = "ClusterLODView";
    std::string m_InstancesBufferKey = "ClusterLODInstances";
    std::string m_ClustersBufferKey = "ClusterLODClusters";
    std::string m_CandidatesBufferKey = "ClusterLODCandidates";
    std::string m_VerticesBufferKey = "ClusterLODVertices";
    std::string m_IndicesBufferKey = "ClusterLODIndices";
    std::string m_MaterialsBufferKey = "ClusterLODMaterials";
    std::string m_CullStateBufferKey = "ClusterLODCullState";
    std::string m_VirtualShadowMaskKey = "View.VirtualShadowMask";
    std::string m_OutputKey = "ClusterLODShadedColor";
    uint32_t m_VisibleCapacity = 4096u;
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
