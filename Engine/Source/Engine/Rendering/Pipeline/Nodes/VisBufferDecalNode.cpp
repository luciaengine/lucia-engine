#include "Engine/Rendering/Pipeline/Nodes/VisBufferDecalNode.h"

#include "Components/Rendering/DecalProjector.h"
#include "Components/Rendering/RenderLayer.h"
#include "Components/SceneViewHidden.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "Engine/Rendering/Pipeline/Features/VisBufferDecalFeature.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/MatrixOps.h"
#include "Rendering/Passes/NextGenRenderOptions.h"

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

bool VisBufferDecalNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    m_Id = std::move(nodeId);
    if (nodeJson.empty())
        return true;

    try
    {
        const nlohmann::json j = nlohmann::json::parse(nodeJson);
        if (j.contains("input") && j["input"].is_string())
            m_InputKey = j["input"].get<std::string>();
        if (j.contains("depth") && j["depth"].is_string())
            m_DepthKey = j["depth"].get<std::string>();
        if (j.contains("worldPos") && j["worldPos"].is_string())
            m_WorldPosKey = j["worldPos"].get<std::string>();
        if (j.contains("normalRoughness") && j["normalRoughness"].is_string())
            m_NormalRoughnessKey = j["normalRoughness"].get<std::string>();
        if (j.contains("output") && j["output"].is_string())
            m_OutputKey = j["output"].get<std::string>();
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = std::string("JSON parse failed: ") + e.what();
        return false;
    }
    return true;
}

void VisBufferDecalNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    IDevice* device = ahead.Services.GetDevice();
    if (!device || ahead.View.worldPaused || ahead.RenderWidth == 0u || ahead.RenderHeight == 0u)
        return;

    auto& feature = ahead.Services.EnsureFeature<VisBufferDecalFeature>();
    const bool active = Passes::GetClusterLodMode() != Passes::ClusterLodMode::Off ||
                        feature.HasViewDecals(ahead.View.id);
    if (!active)
        return;
    feature.RequestPipelinesAhead(*device);
}

void VisBufferDecalNode::DeclareForView(ViewDeclare& d)
{
    const RenderGraph::RGTexture sceneColor = d.ResolveTexture(m_InputKey);
    if (!sceneColor.IsValid())
        return;

    auto& feature = d.Services.EnsureFeature<VisBufferDecalFeature>();
    std::vector<VisBufferDecalGPU> decals = feature.GetViewDecals(d.View.id);

    const CameraData* cam = d.Services.Views().FindCameraData(d.View.cameraId);
    if (Passes::GetClusterLodMode() != Passes::ClusterLodMode::Off && cam != nullptr)
    {
        if (ECS::World* world = ECS::World::FindLiveWorld(d.View.worldId))
        {
            world->Query<ECS::Read<Components::DecalProjector>, ECS::Read<Components::WorldTransform>>()
                .Each([&](ECS::EntityHandle entity, const Components::DecalProjector& comp,
                          const Components::WorldTransform& transform)
            {
                // The raster projector already applied this texture to the lit receiver. The
                // untextured visibility-buffer overlay must not cover it with a flat tint.
                if (comp.ModulateSurface)
                    return;
                float opacity = Math::Clamp01(comp.Opacity) * comp.Tint.a;
                if (!(opacity > 0.0f))
                    return;
                if (d.View.DropsEditorHidden() &&
                    (world->HasComponent<Components::SceneViewHidden>(entity) ||
                     world->HasComponent<Components::SceneViewHiddenInHierarchy>(entity)))
                {
                    return;
                }
                const auto* layer = world->GetComponent<Components::RenderLayer>(entity);
                if (layer && !(layer->mask & d.View.ActiveRenderLayerMask().Bits))
                    return;
                if (comp.DrawDistance > 0.0f)
                {
                    const float dist = (transform.Position - CameraEye(*cam)).Length();
                    if (dist >= comp.DrawDistance)
                        return;
                    if (dist > comp.DistanceFadeStart && comp.DrawDistance > comp.DistanceFadeStart)
                    {
                        const float t = (dist - comp.DistanceFadeStart) / (comp.DrawDistance - comp.DistanceFadeStart);
                        opacity *= Math::Clamp01(1.0f - t);
                    }
                }

                const Mathematics::Matrix4x4 localToWorld =
                    transform.ToMatrix4x4(ViewRelativePoint(*cam, transform.Position));
                VisBufferDecalGPU gpu{};
                gpu.WorldToLocal = Mathematics::Inverse(localToWorld);
                const float intensity = std::max(comp.Intensity, 0.0f);
                gpu.AlbedoOpacity = Mathematics::Vector4(
                    comp.Tint.r * intensity, comp.Tint.g * intensity, comp.Tint.b * intensity, opacity);
                const float minNdot = comp.AngleFade
                    ? std::max(0.0f, std::cos(glm::radians(glm::clamp(comp.EndAngle, 0.0f, 90.0f))))
                    : 0.0f;
                gpu.RoughnessMetallicEdge = Mathematics::Vector4(
                    0.5f, 0.0f, Math::Clamp01(comp.EdgeFeather), minNdot);
                const Mathematics::Vector3 rawFwd =
                    transform.Basis.Transform(Mathematics::Vector3(0.0f, 0.0f, 1.0f));
                const Mathematics::Vector3 fwd =
                    rawFwd.NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
                gpu.DecalForwardAndFlags = Mathematics::Vector4(fwd.x, fwd.y, fwd.z, 0.0f);
                gpu.EmissiveAndOrder = Mathematics::Vector4(0.0f, 0.0f, 0.0f, static_cast<float>(comp.SortOrder));
                decals.push_back(gpu);
            });
        }
    }

    IDevice* device = d.Services.GetDevice();
    if (!device || decals.empty() || d.RenderWidth == 0u || d.RenderHeight == 0u)
    {
        d.PublishTexture(m_OutputKey, sceneColor);
        return;
    }

    VisBufferDecalInputs inputs{};
    inputs.SceneColor = sceneColor;
    inputs.Depth = m_DepthKey.empty() ? d.ViewDepthResolved : d.ResolveTexture(m_DepthKey);
    if (!inputs.Depth.IsValid())
        inputs.Depth = d.ViewDepthResolved;
    inputs.WorldPosDepth = m_WorldPosKey.empty() ? RenderGraph::RGTexture{} : d.ResolveTexture(m_WorldPosKey);
    inputs.NormalRoughness = m_NormalRoughnessKey.empty()
        ? RenderGraph::RGTexture{}
        : d.ResolveTexture(m_NormalRoughnessKey);
    inputs.Width = d.RenderWidth;
    inputs.Height = d.RenderHeight;
    inputs.Decals = decals;
    if (cam)
    {
        inputs.InvViewProj = Mathematics::Inverse(cam->viewProjRel);
        inputs.CameraPos = (cam->renderOriginSector[3] != 0)
            ? CameraEyeRelativeToOrigin(*cam)
            : Mathematics::Vector3(cam->cameraPos.x, cam->cameraPos.y, cam->cameraPos.z);
        inputs.NearPlane = 0.1f;
    }

    const RenderGraph::RGTexture explicitOut =
        (m_OutputKey != m_InputKey) ? d.ResolveTexture(m_OutputKey) : RenderGraph::RGTexture{};
    const VisBufferDecalOutputs out = feature.DeclarePasses(d.Frame, *device, inputs, explicitOut);
    if (out.OutputColor.IsValid() && d.IsPreExposed(sceneColor))
        d.MarkPreExposed(out.OutputColor);
    d.PublishTexture(m_OutputKey, out.OutputColor.IsValid() ? out.OutputColor : sceneColor);
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
