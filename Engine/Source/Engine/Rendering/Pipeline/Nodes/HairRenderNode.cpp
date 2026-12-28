#include "Engine/Rendering/Pipeline/Nodes/HairRenderNode.h"

#include "Components/Rendering/Light.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "Engine/Rendering/ExposureReadbackFeature.h"
#include "Engine/Rendering/HairStrandComponent.h"
#include "Engine/Rendering/Pipeline/Features/HairRenderFeature.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Mathematics/Interpolation.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

bool HairRenderNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    m_Id = std::move(nodeId);
    if (nodeJson.empty())
        return true;

    try
    {
        const nlohmann::json j = nlohmann::json::parse(nodeJson);
        m_DeepOpacity = j.value("deepOpacity", false);
        if (j.contains("input") && j["input"].is_string())
            m_InputKey = j["input"].get<std::string>();
        if (j.contains("depth") && j["depth"].is_string())
            m_DepthKey = j["depth"].get<std::string>();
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

void HairRenderNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    IDevice* device = ahead.Services.GetDevice();
    if (!device || ahead.View.worldPaused || ahead.RenderWidth == 0u || ahead.RenderHeight == 0u)
        return;

    auto& feature = ahead.Services.EnsureFeature<HairRenderFeature>();
    bool hasGroom = feature.HasViewGrooms(ahead.View.id);
    if (!hasGroom)
    {
        if (ECS::World* world = ECS::World::FindLiveWorld(ahead.View.worldId))
        {
            world->Query<ECS::Read<Components::HairStrandGroom>, ECS::Read<Components::WorldTransform>>()
                .Each([&](ECS::EntityHandle, const Components::HairStrandGroom& groom,
                          const Components::WorldTransform&)
            {
                if (groom.Enabled && groom.StrandCount > 0u && groom.VerticesPerStrand >= 2u)
                    hasGroom = true;
            });
        }
    }
    if (!hasGroom)
        return;
    feature.RequestPipelinesAhead(*device);
}

void HairRenderNode::DeclareForView(ViewDeclare& d)
{
    const RenderGraph::RGTexture sceneColor = d.ResolveTexture(m_InputKey);
    if (!sceneColor.IsValid())
        return;

    IDevice* device = d.Services.GetDevice();
    auto& feature = d.Services.EnsureFeature<HairRenderFeature>();

    float weatherWetness = 0.0f;
    if (const WeatherWindGPU* wind = d.Services.FindWorldWeatherWind(d.View.worldId))
    {
        if (wind->Climate.w > 0.5f)
            weatherWetness = Math::Clamp01(wind->Climate.y);
    }

    // Synthesize persistent GPU buffers on first encounter if an ECS HairStrandGroom is present and no manual groom is set.
    if (!feature.HasViewGrooms(d.View.id))
    {
        if (ECS::World* world = ECS::World::FindLiveWorld(d.View.worldId))
        {
            std::vector<HairStrandHeaderGPU> headers;
            std::vector<HairStrandVertexGPU> vertices;
            std::vector<HairMaterialParamsGPU> materials;
            std::vector<uint8_t> materialFollowsWeather;
            HairSimSettings sim{};
            const CameraData* cam = d.Services.Views().FindCameraData(d.View.cameraId);

            world->Query<ECS::Read<Components::HairStrandGroom>, ECS::Read<Components::WorldTransform>>()
                .Each([&](ECS::EntityHandle, const Components::HairStrandGroom& groom,
                          const Components::WorldTransform& transform)
            {
                if (!groom.Enabled || groom.StrandCount == 0u || groom.VerticesPerStrand < 2u)
                    return;
                const uint32_t matIdx = static_cast<uint32_t>(materials.size());
                HairMaterialParamsGPU mat{};
                mat.BaseColorAlpha = groom.BaseColor;
                mat.AbsorptionAndRoughnessM = Mathematics::Vector4(
                    groom.Absorption.x, groom.Absorption.y, groom.Absorption.z, groom.LongitudinalRoughness);
                mat.AzimuthalTiltIorScatter = Mathematics::Vector4(
                    groom.AzimuthalRoughness, groom.CuticleTiltRadians, 1.55f, 0.35f);
                mat.WetnessParams.x = Math::Clamp01(groom.Wetness);
                materials.push_back(mat);
                materialFollowsWeather.push_back(groom.FollowWeatherWetness ? 1u : 0u);

                const Mathematics::Vector3 originRel =
                    cam ? ViewRelativePoint(*cam, transform.Position)
                        : Mathematics::Vector3(static_cast<float>(transform.Position.X),
                                               static_cast<float>(transform.Position.Y),
                                               static_cast<float>(transform.Position.Z));
                const uint32_t strands = std::min(groom.StrandCount, 256u);
                const uint32_t vertsPerStrand = std::clamp(groom.VerticesPerStrand, 2u, 24u);
                const float restSeg = std::max(groom.StrandLength / static_cast<float>(vertsPerStrand - 1u), 1e-3f);
                for (uint32_t s = 0u; s < strands; ++s)
                {
                    const float angle = static_cast<float>(s) * 2.39996323f;
                    const float r = groom.RootSpreadRadius *
                                    std::sqrt((static_cast<float>(s) + 0.5f) / static_cast<float>(strands));
                    const Mathematics::Vector3 rootPos(
                        originRel.x + r * std::cos(angle),
                        originRel.y,
                        originRel.z + r * std::sin(angle));

                    HairStrandHeaderGPU hdr{};
                    hdr.FirstVertex = static_cast<uint32_t>(vertices.size());
                    hdr.VertexCount = vertsPerStrand;
                    hdr.MaterialIndex = matIdx;
                    headers.push_back(hdr);

                    for (uint32_t i = 0u; i < vertsPerStrand; ++i)
                    {
                        const float u = static_cast<float>(i) / static_cast<float>(vertsPerStrand - 1u);
                        const Mathematics::Vector3 p(
                            rootPos.x + std::cos(angle) * 0.03f * u,
                            rootPos.y - restSeg * static_cast<float>(i),
                            rootPos.z + std::sin(angle) * 0.03f * u);
                        HairStrandVertexGPU v{};
                        v.PositionInvMass = Mathematics::Vector4(p.x, p.y, p.z, (i == 0u) ? 0.0f : 1.0f);
                        v.PrevPositionRestLen = Mathematics::Vector4(p.x, p.y, p.z, restSeg);
                        v.VelocityThickness = Mathematics::Vector4(0.0f, 0.0f, 0.0f, groom.StrandRadius);
                        v.TangentAndCoord = Mathematics::Vector4(0.0f, -1.0f, 0.0f, u);
                        vertices.push_back(v);
                    }
                }
                sim.Damping = groom.Damping;
                sim.Stiffness = groom.Stiffness;
                sim.BendingStiffness = groom.BendingStiffness;
            });

            if (!headers.empty() && device)
            {
                feature.SetViewGroom(d.View.id, headers, vertices, materials, {}, sim, materialFollowsWeather);
                if (ECS::World* worldPtr = ECS::World::FindLiveWorld(d.View.worldId))
                {
                    HairLodThresholds thresholds{};
                    bool hasThresholds = false;
                    worldPtr->Query<ECS::Read<Components::HairStrandGroom>>().Each(
                        [&](ECS::EntityHandle, const Components::HairStrandGroom& g)
                        {
                            if (!hasThresholds && g.Enabled)
                            {
                                thresholds.StrandsMaxDistance = g.LodStrandsDistance;
                                thresholds.CardsMaxDistance = g.LodCardsDistance;
                                thresholds.MeshMaxDistance = g.LodMeshDistance;
                                thresholds.HysteresisRatio = g.LodHysteresis;
                                hasThresholds = true;
                            }
                        });
                    if (hasThresholds)
                        feature.SetViewHairLodThresholds(d.View.id, thresholds);
                }
            }
        }
    }

    feature.UpdateViewWeatherWetness(d.View.id, weatherWetness);

    const HairGroomBuffers* groom = feature.GetViewGroom(d.View.id);
    if (!device || !groom || groom->Headers.empty() || groom->Vertices.empty() || groom->Materials.empty() ||
        d.RenderWidth == 0u || d.RenderHeight == 0u)
    {
        d.PublishTexture(m_OutputKey, sceneColor);
        return;
    }

    if (const CameraData* cam = d.Services.Views().FindCameraData(d.View.cameraId);
        cam != nullptr && groom->OpacityBounds.w > 0.0f)
    {
        const Mathematics::Vector3 groomCenter(
            groom->OpacityBounds.x, groom->OpacityBounds.y, groom->OpacityBounds.z);
        const float groomRadius = 0.5f / groom->OpacityBounds.w;
        const Mathematics::Vector3 camPos = (cam->renderOriginSector[3] != 0)
            ? CameraEyeRelativeToOrigin(*cam)
            : Mathematics::Vector3(cam->cameraPos.x, cam->cameraPos.y, cam->cameraPos.z);
        const float projScaleY = std::max(std::abs(cam->proj.Data()[5]), 0.01f);
        const HairLodTier tier = feature.EvaluateViewHairLod(d.View.id, groomCenter, groomRadius, camPos, projScaleY);
        if (tier == HairLodTier::Culled)
        {
            d.PublishTexture(m_OutputKey, sceneColor);
            return;
        }
        if (tier == HairLodTier::Cards || tier == HairLodTier::Mesh)
            (void)feature.EnsureViewLodGeometry(d.View.id, tier);
    }

    auto makePersistentDesc = [](uint64_t bytes, const char* name)
    {
        BufferDesc bd{};
        bd.size = std::max<uint64_t>(bytes, 64u);
        bd.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferSrc | BufferUsage::TransferDst);
        bd.memoryUsage = BufferMemoryUsage::DeviceLocal;
        bd.debugName = name;
        return bd;
    };

    const uint64_t headersBytes = groom->Headers.size() * sizeof(HairStrandHeaderGPU);
    const uint64_t verticesBytes = groom->Vertices.size() * sizeof(HairStrandVertexGPU);
    const uint64_t materialsBytes = groom->Materials.size() * sizeof(HairMaterialParamsGPU);
    const uint64_t collidersBytes =
        std::max<uint64_t>(groom->Colliders.size() * sizeof(HairCapsuleColliderGPU), sizeof(HairCapsuleColliderGPU));

    const std::string viewTag = std::to_string(static_cast<uint32_t>(d.View.id));
    bool hdrInit = false;
    bool vtxInit = false;
    bool matInit = false;
    bool colInit = false;
    const RenderGraph::RGBuffer headersRg = d.Frame.ImportPersistentBuffer(
        ("Hair.Hdr." + viewTag).c_str(), makePersistentDesc(headersBytes, "Hair.Headers"), &hdrInit);
    const RenderGraph::RGBuffer verticesRg = d.Frame.ImportPersistentBuffer(
        ("Hair.Vtx." + viewTag).c_str(), makePersistentDesc(verticesBytes, "Hair.Vertices"), &vtxInit);
    const RenderGraph::RGBuffer materialsRg = d.Frame.ImportPersistentBuffer(
        ("Hair.Mat." + viewTag).c_str(), makePersistentDesc(materialsBytes, "Hair.Materials"), &matInit);
    const RenderGraph::RGBuffer collidersRg = d.Frame.ImportPersistentBuffer(
        ("Hair.Col." + viewTag).c_str(), makePersistentDesc(collidersBytes, "Hair.Colliders"), &colInit);

    const bool revisionChanged = (groom->UploadedRevision != groom->Revision);
    const bool materialRevisionChanged = (groom->UploadedMaterialRevision != groom->MaterialRevision);
    if (revisionChanged || materialRevisionChanged || hdrInit || vtxInit || matInit || colInit)
    {
        auto stageUpload = [&](const char* passName, const RenderGraph::RGBuffer dst, const void* srcData,
                               uint64_t bytes)
        {
            const auto stg = d.Frame.AllocUpload(bytes, 16u);
            if (!stg.Valid())
                return;
            if (srcData)
                std::memcpy(stg.Ptr, srcData, static_cast<size_t>(bytes));
            else
                std::memset(stg.Ptr, 0, static_cast<size_t>(bytes));
            d.Frame.AddPass(
                passName, PassPhase::kDefault,
                [dst](RenderGraph::RGPassBuilder& b) { b.Write(dst, RenderGraph::RGBufferWrite::CopyDst); },
                [stg, dst, bytes](RenderGraph::RGContext& ctx)
                {
                    if (ctx.Cmd)
                        ctx.Cmd->CopyBuffer(stg.Buffer, ctx.GetBuffer(dst), bytes, stg.Offset, 0u);
                });
        };
        if (revisionChanged || hdrInit)
            stageUpload("Hair.UploadHeaders", headersRg, groom->Headers.data(), headersBytes);
        if (revisionChanged || vtxInit)
            stageUpload("Hair.UploadVertices", verticesRg, groom->Vertices.data(), verticesBytes);
        if (revisionChanged || materialRevisionChanged || matInit)
            stageUpload("Hair.UploadMaterials", materialsRg, groom->Materials.data(), materialsBytes);
        if (revisionChanged || colInit)
        {
            stageUpload("Hair.UploadColliders", collidersRg,
                        groom->Colliders.empty() ? nullptr : groom->Colliders.data(), collidersBytes);
        }
        groom->UploadedRevision = groom->Revision;
        groom->UploadedMaterialRevision = groom->MaterialRevision;
    }

    HairSimulateInputs simIn{};
    simIn.HeadersBuffer = headersRg;
    simIn.HeadersBytes = headersBytes;
    simIn.VerticesBuffer = verticesRg;
    simIn.VerticesBytes = verticesBytes;
    simIn.CollidersBuffer = collidersRg;
    simIn.CollidersBytes = collidersBytes;
    simIn.StrandCount = static_cast<uint32_t>(groom->Headers.size());
    simIn.ColliderCount = static_cast<uint32_t>(groom->Colliders.size());
    simIn.Settings = groom->SimSettings;
    feature.DeclareSimulatePass(d.Frame, *device, simIn);

    HairShadeInputs shadeIn{};
    shadeIn.SceneColor = sceneColor;
    if (m_DeepOpacity)
        shadeIn.OpacityBounds = groom->OpacityBounds;
    shadeIn.SceneDepth = m_DepthKey.empty() ? d.ViewDepthResolved : d.ResolveTexture(m_DepthKey);
    if (!shadeIn.SceneDepth.IsValid())
        shadeIn.SceneDepth = d.ViewDepthResolved;
    shadeIn.HeadersBuffer = headersRg;
    shadeIn.HeadersBytes = headersBytes;
    shadeIn.VerticesBuffer = verticesRg;
    shadeIn.VerticesBytes = verticesBytes;
    shadeIn.MaterialsBuffer = materialsRg;
    shadeIn.MaterialsBytes = materialsBytes;
    shadeIn.StrandCount = static_cast<uint32_t>(groom->Headers.size());
    shadeIn.MaterialCount = static_cast<uint32_t>(groom->Materials.size());
    shadeIn.Settings.Width = d.RenderWidth;
    shadeIn.Settings.Height = d.RenderHeight;
    if (const CameraData* cam = d.Services.Views().FindCameraData(d.View.cameraId))
    {
        shadeIn.Settings.ViewProj = cam->viewProjRel;
        shadeIn.Settings.CameraPos = (cam->renderOriginSector[3] != 0)
            ? CameraEyeRelativeToOrigin(*cam)
            : Mathematics::Vector3(cam->cameraPos.x, cam->cameraPos.y, cam->cameraPos.z);
        shadeIn.Settings.NearPlane = 0.1f;
    }

    float preExposureScale = 1.0f;
    if (d.IsPreExposed(sceneColor))
    {
        const PostProcessSettings pp =
            d.Services.GetEffectivePostProcessSettings(d.View.id, d.View.worldId);
        float scale = pp.Exposure;
        if (pp.IsAutoExposureActive())
        {
            auto& readback = d.Services.EnsureFeature<ExposureReadbackFeature>(d.Services.Views());
            readback.SetReadbackEnabled(d.View.id, true);
            float adapted = 0.0f;
            if (readback.TryResolveAdaptedExposure(d.View.id, adapted))
                scale = adapted;
        }
        preExposureScale = std::clamp(scale, 1.0e-6f, 1.0e4f);
    }

    const auto lights = d.Services.GetWorldLights(d.View.worldId);
    for (const auto& light : lights)
    {
        if (light.type == GameEngine::Components::LightType::Directional)
        {
            shadeIn.Settings.SunDirection =
                Mathematics::Vector3(-light.directionWS[0], -light.directionWS[1], -light.directionWS[2]);
            shadeIn.Settings.SunIntensity = std::max(light.intensity, 0.0f) * preExposureScale;
            break;
        }
    }

    const RenderGraph::RGTexture explicitOut =
        (m_OutputKey != m_InputKey) ? d.ResolveTexture(m_OutputKey) : RenderGraph::RGTexture{};
    const RenderGraph::RGTexture out = feature.DeclareShadePass(d.Frame, *device, shadeIn, explicitOut);
    if (out.IsValid() && d.IsPreExposed(sceneColor))
        d.MarkPreExposed(out);
    d.PublishTexture(m_OutputKey, out.IsValid() ? out : sceneColor);
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
