#include "Engine/Rendering/Pipeline/Nodes/ClusterLODVisPipelineNode.h"

#include "Engine/Rendering/ClusterLOD/ClusterLODFeature.h"
#include "Engine/Rendering/ClusterLOD/ClusterLODSoftwareRaster.h"
#include "Engine/Rendering/ClusterLOD/ClusterLODVisMaterialShade.h"
#include "Engine/Rendering/ClusterLOD/ClusterLODVisPipelineFeature.h"
#include "Engine/Rendering/IEnvironmentSource.h"
#include "Engine/Rendering/ImageBasedLightingFeature.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/SurfaceBlendFeature.h"
#include "Engine/Rendering/TextureService.h"
#include "Rendering/Passes/NextGenRenderOptions.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <vector>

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
        if (j.contains("compressedDesc") && j["compressedDesc"].is_string())
            m_CompressedDescBufferKey = j["compressedDesc"].get<std::string>();
        if (j.contains("compressedWords") && j["compressedWords"].is_string())
            m_CompressedWordsBufferKey = j["compressedWords"].get<std::string>();
        if (j.contains("materials") && j["materials"].is_string())
            m_MaterialsBufferKey = j["materials"].get<std::string>();
        if (j.contains("cullState") && j["cullState"].is_string())
            m_CullStateBufferKey = j["cullState"].get<std::string>();
        if (j.contains("dagState") && j["dagState"].is_string())
            m_DagStateBufferKey = j["dagState"].get<std::string>();
        if (j.contains("indirectArgs") && j["indirectArgs"].is_string())
            m_IndirectArgsBufferKey = j["indirectArgs"].get<std::string>();
        if (j.contains("virtualShadowMask") && j["virtualShadowMask"].is_string())
            m_VirtualShadowMaskKey = j["virtualShadowMask"].get<std::string>();
        if (j.contains("wrcIrradiance") && j["wrcIrradiance"].is_string())
            m_WrcIrradianceKey = j["wrcIrradiance"].get<std::string>();
        if (j.contains("restirDirect") && j["restirDirect"].is_string())
            m_RestirDirectKey = j["restirDirect"].get<std::string>();
        if (j.contains("restirSpecular") && j["restirSpecular"].is_string())
            m_RestirSpecularKey = j["restirSpecular"].get<std::string>();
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
        if (j.contains("visibleOut") && j["visibleOut"].is_string())
            m_VisibleOutKey = j["visibleOut"].get<std::string>();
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
    if (!device)
        return;
    if (!ClusterLODSoftwareRasterizer::IsDeviceSupported(*device, kClusterLODVisPipelineMinStorageBuffers))
    {
        d.Services.EnsureFeature<ClusterLODVisPipelineFeature>().RequestPipelinesAhead(*device);
        return;
    }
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
    if (!m_CompressedDescBufferKey.empty())
    {
        const PipelineBufferBindingRG compDesc = d.ResolveBuffer(m_CompressedDescBufferKey);
        const PipelineBufferBindingRG compWords = d.ResolveBuffer(m_CompressedWordsBufferKey);
        if (compDesc.Graph.IsValid() && compWords.Graph.IsValid())
        {
            inputs.CompressedDescBuffer = compDesc.Graph;
            inputs.CompressedDescBytes = compDesc.Size;
            inputs.CompressedWordsBuffer = compWords.Graph;
            inputs.CompressedWordsBytes = compWords.Size;
            inputs.UseCompressedVertices = true;
        }
    }
    inputs.MaterialsBuffer = matBuf.Graph;
    inputs.MaterialsBytes = matBuf.Size;
    if (!m_CullStateBufferKey.empty())
        inputs.CullStateBuffer = d.ResolveBuffer(m_CullStateBufferKey).Graph;
    if (!m_IndirectArgsBufferKey.empty())
        inputs.IndirectArgsBuffer = d.ResolveBuffer(m_IndirectArgsBufferKey).Graph;

    // Populate live world directional sun + ambient light parameters.
    {
        const auto worldLights = d.Services.GetWorldLights(d.View.worldId);
        bool foundDir = false;
        float ambR = 0.0f, ambG = 0.0f, ambB = 0.0f;
        bool foundAmb = false;
        for (const auto& light : worldLights)
        {
            if (!light.castsLight)
                continue;
            if (!foundDir && light.type == GameEngine::Components::LightType::Directional)
            {
                inputs.Params.SunDirectionAndIntensity = Mathematics::Vector4{
                    -light.directionWS[0], -light.directionWS[1], -light.directionWS[2], light.intensity};
                inputs.Params.SunColorAndHasVsm = Mathematics::Vector4{
                    light.color[0], light.color[1], light.color[2], 0.0f};
                foundDir = true;
            }
            else if (light.type == GameEngine::Components::LightType::Ambient)
            {
                ambR += light.color[0] * light.intensity;
                ambG += light.color[1] * light.intensity;
                ambB += light.color[2] * light.intensity;
                foundAmb = true;
            }
        }
        if (foundAmb)
            inputs.Params.AmbientSkyAndGround = Mathematics::Vector4{ambR, ambG, ambB, 1.0f};
    }

    // Bind clustered local lights when all 5 forward buffers are published.
    {
        const PipelineBufferBindingRG lightIdx = d.ResolveBuffer(Names::Res::LightIndexBuffer);
        const PipelineBufferBindingRG clusterBuf = d.ResolveBuffer(Names::Res::ClusterBuffer);
        const PipelineBufferBindingRG clusterParams = d.ResolveBuffer(Names::Res::ClusterParams);
        const PipelineBufferBindingRG lightBuf = d.ResolveBuffer(Names::Res::LightBuffer);
        const PipelineBufferBindingRG viewParams = d.ResolveBuffer(Names::Res::ViewParams);
        if (lightIdx.Graph.IsValid() && clusterBuf.Graph.IsValid() && clusterParams.Graph.IsValid() &&
            lightBuf.Graph.IsValid() && viewParams.Graph.IsValid())
        {
            inputs.LightIndexBuffer = lightIdx.Graph;
            inputs.LightIndexBytes = lightIdx.Size;
            inputs.ClusterBuffer = clusterBuf.Graph;
            inputs.ClusterBytes = clusterBuf.Size;
            inputs.ClusterParamsBuffer = clusterParams.Graph;
            inputs.ClusterParamsBytes = clusterParams.Size;
            inputs.LightBuffer = lightBuf.Graph;
            inputs.LightBytes = lightBuf.Size;
            inputs.ViewParamsBuffer = viewParams.Graph;
            inputs.ViewParamsBytes = viewParams.Size;
            inputs.HasClusteredLights = true;
        }
    }

    // Bind DDGI screen-space irradiance or sky IBL irradiance cube when available.
    if (const RenderGraph::RGTexture ddgiTex = d.ResolveTexture(Names::View::DDGIResolveIrradiance);
        ddgiTex.IsValid())
    {
        inputs.DdgiIrradiance = ddgiTex;
        inputs.HasDdgiIrradiance = true;
    }
    if (!m_WrcIrradianceKey.empty())
    {
        if (const RenderGraph::RGTexture wrcTex = d.ResolveTexture(m_WrcIrradianceKey); wrcTex.IsValid())
        {
            inputs.WrcIrradiance = wrcTex;
            inputs.HasWrcGi = true;
        }
    }
    if (!m_RestirDirectKey.empty())
    {
        if (const RenderGraph::RGTexture rdTex = d.ResolveTexture(m_RestirDirectKey); rdTex.IsValid())
        {
            inputs.RestirDirect = rdTex;
            inputs.HasRestirDirect = true;
        }
    }
    if (!m_RestirSpecularKey.empty())
    {
        if (const RenderGraph::RGTexture rsTex = d.ResolveTexture(m_RestirSpecularKey); rsTex.IsValid())
        {
            inputs.RestirSpecular = rsTex;
            inputs.HasRestirSpecular = true;
        }
    }
    {
        const auto localShadows = d.Services.GetLocalShadowViewRG(d.Frame, d.View.id);
        if (localShadows.SpotShadowMap.IsValid() && localShadows.SpotShadowData.Valid())
        {
            inputs.SpotShadowMap = localShadows.SpotShadowMap;
            inputs.SpotShadowDataRaw = localShadows.SpotShadowData.Buffer;
            inputs.SpotShadowDataOffset = localShadows.SpotShadowData.Offset;
            inputs.SpotShadowDataBytes = sizeof(SpotShadowDataGPU);
            inputs.HasLocalShadows = true;
        }
        if (localShadows.PointShadowMap.IsValid() && localShadows.PointShadowDataBuffer.IsValid() &&
            localShadows.PointShadowDataBytes > 0u)
        {
            inputs.PointShadowMap = localShadows.PointShadowMap;
            inputs.PointShadowDataRaw = localShadows.PointShadowDataBuffer;
            inputs.PointShadowDataOffset = localShadows.PointShadowDataOffset;
            inputs.PointShadowDataBytes = localShadows.PointShadowDataBytes;
            inputs.HasLocalShadows = true;
        }
    }
    std::vector<ClusterLODTranslucentDraw> translucentDraws;
    if (const auto* clodFeat = d.Services.GetFeature<ClusterLODFeature>())
    {
        const auto snap = clodFeat->GetCachedGpuSceneSnapshot(d.View.worldId);
        if (snap && snap->Valid())
        {
            const CameraData* camera = d.Services.Views().FindCameraData(d.View.cameraId);
            const auto eye = camera ? CameraEye(*camera) : Mathematics::WorldPosition{};
            const auto originSector = camera ? CameraRenderOriginSector(*camera) : Mathematics::Vector3Int{};
            const double ox = static_cast<double>(originSector.X) * Mathematics::kWorldSectorSize;
            const double oy = static_cast<double>(originSector.Y) * Mathematics::kWorldSectorSize;
            const double oz = static_cast<double>(originSector.Z) * Mathematics::kWorldSectorSize;
            const float camX = static_cast<float>(eye.X - ox);
            const float camY = static_cast<float>(eye.Y - oy);
            const float camZ = static_cast<float>(eye.Z - oz);

            std::vector<uint32_t> stack;
            for (uint32_t instIdx = 0u; instIdx < static_cast<uint32_t>(snap->Instances.size()); ++instIdx)
            {
                const ClusterLODInstanceGPU& inst = snap->Instances[instIdx];
                const uint32_t instFlags = static_cast<uint32_t>(inst.boundsScaleFlags[1]);
                if ((instFlags & kClusterLODInstFlagTranslucent) == 0u)
                    continue;
                const uint32_t rootNode = std::bit_cast<uint32_t>(inst.boundsScaleFlags[2]);
                if (rootNode >= static_cast<uint32_t>(snap->Nodes.size()))
                    continue;
                const uint32_t matIdx =
                    instIdx < static_cast<uint32_t>(snap->InstanceMaterialIndices.size())
                        ? snap->InstanceMaterialIndices[instIdx]
                        : 0u;
                const float dx = inst.modelMatrix[12] - camX;
                const float dy = inst.modelMatrix[13] - camY;
                const float dz = inst.modelMatrix[14] - camZ;
                const float distSq = dx * dx + dy * dy + dz * dz;
                stack.clear();
                stack.push_back(rootNode);
                while (!stack.empty())
                {
                    const uint32_t nodeIdx = stack.back();
                    stack.pop_back();
                    if (nodeIdx >= static_cast<uint32_t>(snap->Nodes.size()))
                        continue;
                    const ClusterLODNodeGPU& node = snap->Nodes[nodeIdx];
                    const uint32_t clusterCount = node.childAndPage[3] & kClusterLODNodeClusterCountMask;
                    const bool isLeaf = (node.childAndPage[3] & kClusterLODNodeFlagLeaf) != 0u;
                    if (isLeaf || node.childAndPage[1] == 0u)
                    {
                        for (uint32_t ci = 0u; ci < clusterCount; ++ci)
                        {
                            const uint32_t clusterIdx = node.childAndPage[2] + ci;
                            if (clusterIdx >= static_cast<uint32_t>(snap->Clusters.size()))
                                continue;
                            const uint32_t triCount = snap->Clusters[clusterIdx].geomRange[3];
                            if (triCount > 0u)
                            {
                                translucentDraws.push_back(ClusterLODTranslucentDraw{
                                    instIdx, clusterIdx, triCount * 3u, matIdx, distSq});
                            }
                        }
                    }
                    else
                    {
                        for (uint32_t ci = 0u; ci < node.childAndPage[1]; ++ci)
                            stack.push_back(node.childAndPage[0] + ci);
                    }
                }
            }
        }
    }
    inputs.TranslucentDraws = translucentDraws;
    if (const auto* ibl = d.Services.GetFeature<ImageBasedLightingFeature>())
    {
        if (ibl->GetIrradianceCube().IsValid())
        {
            inputs.IblIrradiance = d.Frame.ImportExternalTexture(
                "CLOD.IblIrradiance", ibl->GetIrradianceCube(), ResourceState::ShaderResource,
                TextureFormat::R16G16B16A16_FLOAT, 1u, ImageBasedLightingFeature::kNumCaptureFaces);
            inputs.HasIblIrradiance = inputs.IblIrradiance.IsValid();
        }
        if (ibl->GetPrefilterCube().IsValid() && ibl->GetBrdfLut().IsValid())
        {
            inputs.IblPrefilter = d.Frame.ImportExternalTexture(
                "CLOD.IblPrefilter", ibl->GetPrefilterCube(), ResourceState::ShaderResource,
                TextureFormat::R16G16B16A16_FLOAT, std::max(1u, ibl->GetPrefilterMipCount()),
                ImageBasedLightingFeature::kNumCaptureFaces);
            inputs.IblBrdfLut = d.Frame.ImportExternalTexture(
                "CLOD.IblBrdfLut", ibl->GetBrdfLut(), ResourceState::ShaderResource,
                TextureFormat::R16G16_FLOAT, 1u, 1u);
            inputs.HasIblSpecular = inputs.IblPrefilter.IsValid() && inputs.IblBrdfLut.IsValid();
        }
    }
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
    if (auto* clodFeatMut = d.Services.GetFeature<ClusterLODFeature>())
    {
        const RenderGraph::RGBuffer dagStateBuf =
            m_DagStateBufferKey.empty() ? RenderGraph::RGBuffer{} : d.ResolveBuffer(m_DagStateBufferKey).Graph;
        clodFeatMut->DeclareGpuTelemetryReadback(*device, d.Frame, d.View.worldId, out.CullStateBuffer, dagStateBuf,
                                                 out.OcclusionStatsBuffer);
    }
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
    if (out.VisibleBuffer.IsValid() && !m_VisibleOutKey.empty())
    {
        PipelineBufferBindingRG visibleBinding{};
        visibleBinding.Graph = out.VisibleBuffer;
        visibleBinding.Size = static_cast<uint64_t>(m_VisibleCapacity) * sizeof(ClusterLODVisibleClusterGPU);
        d.PublishBuffer(m_VisibleOutKey, visibleBinding);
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
                    const auto samples = d.Frame.Graph().ResourceDesc(sbId.Id).SampleCount;
                    const bool mayDefer = d.View.purpose == ViewPurpose::EditorScene &&
                                          device->BuildsPipelineRequestsOffCallingThread() && samples == 1u;
                    const auto state = mayDefer ? sbFeature.RequestPipelinesAhead(*device, samples, true)
                                                : PipelineBuildState::Warm;
                    if (state != PipelineBuildState::Warm)
                    {
                        // The composited color can differ from the original IDs.
                        d.PublishTexture(Names::View::SurfaceBlendIdWritten, {});
                        if (state == PipelineBuildState::Pending)
                            d.Services.Views().RequestViewFrame(d.View.id);
                    }
                    else
                    {
                        const auto stamped = sbFeature.DeclareClusterLodIdStampPass(
                            d.Frame, *device, d.View.worldId, pp, sbId, sceneDepth, out.Depth, out.VisBuffer,
                            d.RenderWidth, d.RenderHeight);
                        if (stamped.IsValid())
                        {
                            d.PublishTexture(Names::View::SurfaceBlendId, stamped);
                            d.PublishTexture(Names::View::SurfaceBlendIdWritten, stamped);
                        }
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
