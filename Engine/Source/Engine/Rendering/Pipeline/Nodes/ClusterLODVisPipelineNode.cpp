#include "Engine/Rendering/Pipeline/Nodes/ClusterLODVisPipelineNode.h"

#include "Engine/Rendering/ClusterLOD/ClusterLODVisPipelineFeature.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/SurfaceBlendFeature.h"
#include "Engine/Rendering/TextureService.h"
#include "Rendering/Passes/NextGenRenderOptions.h"

#include <nlohmann/json.hpp>

#include <algorithm>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

bool ClusterLODVisPipelineNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    m_Id = std::move(nodeId);
    if (nodeJson.empty())
        return true;

    try
    {
        const nlohmann::json j = nlohmann::json::parse(nodeJson);
        if (j.contains("viewBuffer") && j["viewBuffer"].is_string())
            m_ViewBufferKey = j["viewBuffer"].get<std::string>();
        if (j.contains("instances") && j["instances"].is_string())
            m_InstancesBufferKey = j["instances"].get<std::string>();
        if (j.contains("clusters") && j["clusters"].is_string())
            m_ClustersBufferKey = j["clusters"].get<std::string>();
        if (j.contains("candidates") && j["candidates"].is_string())
            m_CandidatesBufferKey = j["candidates"].get<std::string>();
        if (j.contains("vertices") && j["vertices"].is_string())
            m_VerticesBufferKey = j["vertices"].get<std::string>();
        if (j.contains("indices") && j["indices"].is_string())
            m_IndicesBufferKey = j["indices"].get<std::string>();
        if (j.contains("materials") && j["materials"].is_string())
            m_MaterialsBufferKey = j["materials"].get<std::string>();
        if (j.contains("cullState") && j["cullState"].is_string())
            m_CullStateBufferKey = j["cullState"].get<std::string>();
        if (j.contains("virtualShadowMask") && j["virtualShadowMask"].is_string())
            m_VirtualShadowMaskKey = j["virtualShadowMask"].get<std::string>();
        if (j.contains("hzb") && j["hzb"].is_string())
            m_HzbKey = j["hzb"].get<std::string>();
        if (j.contains("sceneColor") && j["sceneColor"].is_string())
            m_SceneColorKey = j["sceneColor"].get<std::string>();
        if (j.contains("sceneDepth") && j["sceneDepth"].is_string())
            m_SceneDepthKey = j["sceneDepth"].get<std::string>();
        if (j.contains("output") && j["output"].is_string())
            m_OutputKey = j["output"].get<std::string>();
        if (j.contains("depthOut") && j["depthOut"].is_string())
            m_DepthOutKey = j["depthOut"].get<std::string>();
        if (j.contains("normalOut") && j["normalOut"].is_string())
            m_NormalOutKey = j["normalOut"].get<std::string>();
        if (j.contains("visBufferOut") && j["visBufferOut"].is_string())
            m_VisBufferOutKey = j["visBufferOut"].get<std::string>();
        if (j.contains("visibleCapacity") && j["visibleCapacity"].is_number_unsigned())
            m_VisibleCapacity = std::max(64u, j["visibleCapacity"].get<uint32_t>());
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = std::string("JSON parse failed: ") + e.what();
        return false;
    }
    return true;
}

void ClusterLODVisPipelineNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    IDevice* device = ahead.Services.GetDevice();
    if (!device || ahead.RenderWidth == 0u || ahead.RenderHeight == 0u)
        return;
    ahead.Services.EnsureFeature<ClusterLODVisPipelineFeature>().RequestPipelinesAhead(*device);
}

void ClusterLODVisPipelineNode::DeclareForView(ViewDeclare& d)
{
    if (Passes::GetClusterLodMode() == Passes::ClusterLodMode::Off)
        return;

    IDevice* device = d.Services.GetDevice();
    const PipelineBufferBindingRG viewBuf = d.ResolveBuffer(m_ViewBufferKey);
    const PipelineBufferBindingRG instBuf = d.ResolveBuffer(m_InstancesBufferKey);
    const PipelineBufferBindingRG clusBuf = d.ResolveBuffer(m_ClustersBufferKey);
    const PipelineBufferBindingRG candBuf = d.ResolveBuffer(m_CandidatesBufferKey);
    const PipelineBufferBindingRG vtxBuf = d.ResolveBuffer(m_VerticesBufferKey);
    const PipelineBufferBindingRG idxBuf = d.ResolveBuffer(m_IndicesBufferKey);
    const PipelineBufferBindingRG matBuf = d.ResolveBuffer(m_MaterialsBufferKey);

    if (!device || !viewBuf.Graph.IsValid() || !instBuf.Graph.IsValid() || !clusBuf.Graph.IsValid() ||
        !candBuf.Graph.IsValid() || !vtxBuf.Graph.IsValid() || !idxBuf.Graph.IsValid() || !matBuf.Graph.IsValid() ||
        d.RenderWidth == 0u || d.RenderHeight == 0u)
    {
        return;
    }

    ClusterLODVisPipelineInputs inputs{};
    inputs.Width = d.RenderWidth;
    inputs.Height = d.RenderHeight;
    inputs.ViewBuffer = viewBuf.Graph;
    inputs.ViewBufferBytes = viewBuf.Size;
    inputs.InstancesBuffer = instBuf.Graph;
    inputs.InstancesBytes = instBuf.Size;
    inputs.ClustersBuffer = clusBuf.Graph;
    inputs.ClustersBytes = clusBuf.Size;
    inputs.CandidatesBuffer = candBuf.Graph;
    inputs.CandidatesBytes = candBuf.Size;
    inputs.VerticesBuffer = vtxBuf.Graph;
    inputs.VerticesBytes = vtxBuf.Size;
    inputs.IndicesBuffer = idxBuf.Graph;
    inputs.IndicesBytes = idxBuf.Size;
    inputs.MaterialsBuffer = matBuf.Graph;
    inputs.MaterialsBytes = matBuf.Size;
    if (!m_CullStateBufferKey.empty())
        inputs.CullStateBuffer = d.ResolveBuffer(m_CullStateBufferKey).Graph;
    inputs.CandidateCount = static_cast<uint32_t>(candBuf.Size / sizeof(ClusterLODVisibleClusterGPU));
    inputs.MaterialCount = std::max(1u, static_cast<uint32_t>(matBuf.Size / sizeof(ClusterLODVisMaterialGPU)));
    inputs.VisibleCapacity = m_VisibleCapacity;
    inputs.VirtualShadowMask =
        m_VirtualShadowMaskKey.empty() ? RenderGraph::RGTexture{} : d.ResolveTexture(m_VirtualShadowMaskKey);
    const RenderGraph::RGTexture hzb =
        m_HzbKey.empty() ? RenderGraph::RGTexture{} : d.ResolveTexture(m_HzbKey);
    if (hzb.IsValid())
    {
        inputs.HzbTexture = hzb;
        inputs.EnableTwoPassHzbOcclusion = true;
    }
    inputs.PreferMeshShaders = (Passes::GetClusterLodMode() == Passes::ClusterLodMode::MeshShader);
    inputs.BindlessSet =
        d.Services.Textures().IsBindlessEnabled() ? d.Services.Textures().BindlessTextureSet() : DescriptorSetHandle{};

    auto& feature = d.Services.EnsureFeature<ClusterLODVisPipelineFeature>();
    const ClusterLODVisPipelineOutputs out = feature.DeclarePasses(d.Frame, *device, inputs);
    if (out.Depth.IsValid() && !m_DepthOutKey.empty())
        d.PublishTexture(m_DepthOutKey, out.Depth);
    if (out.NormalRoughness.IsValid() && !m_NormalOutKey.empty())
        d.PublishTexture(m_NormalOutKey, out.NormalRoughness);
    if (out.VisBuffer.IsValid() && !m_VisBufferOutKey.empty())
    {
        PipelineBufferBindingRG visBinding{};
        visBinding.Graph = out.VisBuffer;
        visBinding.Size = static_cast<uint64_t>(d.RenderWidth) * d.RenderHeight * 2u * sizeof(uint32_t);
        d.PublishBuffer(m_VisBufferOutKey, visBinding);
    }
    if (out.ShadedColor.IsValid())
    {
        const RenderGraph::RGTexture sceneColor =
            m_SceneColorKey.empty() ? RenderGraph::RGTexture{} : d.ResolveTexture(m_SceneColorKey);
        const RenderGraph::RGTexture sceneDepth =
            m_SceneDepthKey.empty() ? RenderGraph::RGTexture{} : d.ResolveTexture(m_SceneDepthKey);
        if (sceneColor.IsValid() && out.Depth.IsValid())
        {
            const ClusterLODVisCompositeOutputs comp = feature.DeclareCompositePass(
                d.Frame, *device, sceneColor, sceneDepth, out.ShadedColor, out.Depth, d.RenderWidth, d.RenderHeight);
            if (comp.CompositeColor.IsValid())
            {
                d.PublishTexture(m_OutputKey, comp.CompositeColor);
                d.PublishTexture(m_SceneColorKey, comp.CompositeColor);
                if (const RenderGraph::RGTexture sbId = d.ResolveTexture(Names::View::SurfaceBlendIdWritten);
                    sbId.IsValid() && sceneDepth.IsValid() && out.VisBuffer.IsValid())
                {
                    auto& sbFeature = d.Services.EnsureFeature<SurfaceBlendFeature>();
                    const PostProcessSettings& pp =
                        d.Services.GetEffectivePostProcessSettings(d.View.id, d.View.worldId);
                    const RenderGraph::RGTexture stamped = sbFeature.DeclareClusterLodIdStampPass(
                        d.Frame, *device, d.View.worldId, pp, sbId, sceneDepth, out.Depth, out.VisBuffer,
                        d.RenderWidth, d.RenderHeight);
                    if (stamped.IsValid())
                    {
                        d.PublishTexture(Names::View::SurfaceBlendId, stamped);
                        d.PublishTexture(Names::View::SurfaceBlendIdWritten, stamped);
                    }
                }
                if (comp.CompositeDepth.IsValid() && !m_SceneDepthKey.empty())
                    d.PublishTexture(m_SceneDepthKey, comp.CompositeDepth);
                return;
            }
        }
        d.PublishTexture(m_OutputKey, out.ShadedColor);
    }
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
