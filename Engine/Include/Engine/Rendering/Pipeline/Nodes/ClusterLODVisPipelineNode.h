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
    std::string m_CompressedDescBufferKey = "ClusterLODCompressedDesc";
    std::string m_CompressedWordsBufferKey = "ClusterLODCompressedWords";
    std::string m_MaterialsBufferKey = "ClusterLODMaterials";
    std::string m_CullStateBufferKey = "ClusterLODCullState";
    std::string m_DagStateBufferKey = "ClusterLODDagState";
    std::string m_IndirectArgsBufferKey = "ClusterLODIndirectArgs";
    std::string m_VirtualShadowMaskKey = "View.VirtualShadowMask";
    std::string m_WrcIrradianceKey = "HDRWorldRadiance";
    std::string m_RestirDirectKey = "HDRRestirDirect";
    std::string m_RestirSpecularKey = "HDRSpecularGI";
    std::string m_HzbKey = "View.HZB";
    std::string m_SceneColorKey = "SceneColor";
    std::string m_SceneDepthKey = "View.DepthResolved";
    std::string m_OutputKey = "ClusterLODShadedColor";
    std::string m_DepthOutKey = "ClusterLODVisDepth";
    std::string m_NormalOutKey = "ClusterLODVisNormalRoughness";
    std::string m_VisBufferOutKey = "ClusterLODVisBuffer";
    std::string m_VisibleOutKey = "ClusterLODVisible";
    uint32_t m_VisibleCapacity = 4096u;
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
