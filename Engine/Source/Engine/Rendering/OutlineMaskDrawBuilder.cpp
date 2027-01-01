#include "Engine/Rendering/OutlineMaskDrawBuilder.h"

#include "Components/Animation/SkeletonRef.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECSModules/Rendering/SkeletonStore.h"
#include "Engine/Rendering/Impostors/ImpostorStage.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MaterialSystem.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"
#include "Engine/Rendering/ViewLodPolicy.h"
#include "Engine/Rendering/ViewRegistry.h"
#include "Mathematics/Interpolation.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Core/GPUInstanceWorldKey.h"
#include "Rendering/Core/GPUScene.h"
#include "Rendering/Geometry/VertexAttributeFlags.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>

namespace GameEngine::Engine::Renderer
{

OutlineMaskDrawBuilder::OutlineMaskDrawBuilder(ECS::World& world, RenderServices& services,
                                               const Rendering::CameraData& camera, uint32 viewId)
    : m_World(world), m_Services(services), m_Meshes(services.GetMeshGPURegistry()), m_Camera(camera),
      m_ViewId(viewId), m_WindTime(services.GetShaderAnimationTimeSeconds())
{
}

bool OutlineMaskDrawBuilder::AppendMesh(ECS::EntityHandle entity, const Components::WorldTransform& transform,
                                        uint64 meshGpuHandleId, bool allowSkinning,
                                        const Rendering::Passes::OutlineMaskSurface& surface, uint32 plantInstance)
{
    const MeshGPUHandle handle(meshGpuHandleId);
    if (!handle.IsValid())
    {
        ++m_UnboundMeshes;
        return false;
    }
    const Rendering::MeshGPUEntry* entry = m_Meshes.Find(handle);
    if (!entry)
    {
        ++m_UnknownMeshes;
        return false;
    }
    Rendering::MeshGPUEntryBindings bindings{};
    if (!m_Meshes.TryGetDrawableBindings(*entry, bindings) || entry->indexCount == 0)
        return false;

    Rendering::Passes::OutlineMaskDraw draw{};
    draw.Surface = surface;
    draw.Surface.AlphaCutoff = Math::Clamp01(surface.AlphaCutoff);
    draw.WindTime = m_WindTime;
    draw.Skinned = allowSkinning && Rendering::IsSkinned(entry->vertexFlags) && bindings.jointsVB.IsValid() &&
                   bindings.weightsVB.IsValid();
    if (draw.Skinned)
    {
        // Offset 0 is the identity block the atlas seeds each frame: a mesh with no active animation draws its bind pose.
        const auto* skeleton = m_World.GetComponent<Components::SkeletonRef>(entity);
        if (skeleton && skeleton->runtimeId != 0)
            if (const auto* runtime = SkeletonStore::Instance().GetRuntime(skeleton->runtimeId))
                draw.PaletteOffset = runtime->AtlasPaletteOffsetBones;
    }

    uint32 level = 0;
    if (plantInstance == UINT32_MAX)
    {
        const auto model = transform.ToMatrix4x4(ViewRelativePoint(m_Camera, transform.GetPosition())).GetGLM();
        draw.ViewProjectionModel = Mathematics::Matrix4x4(m_Camera.viewProjRel.GetGLM() * model);
    }
    else
    {
        const auto* scene = m_Services.GetGPUScene();
        if (!scene || plantInstance >= scene->GetInstances().size())
            return false;
        const auto& row = scene->GetInstances()[plantInstance];
        if (row.meshIndex != entry->gpuMeshIndex || row.meshIndex >= scene->GetMeshes().size() ||
            Rendering::UnpackWorldKey16(row.flags) != Rendering::PackWorldKey16(m_World.GetWorldId()))
            return false;

        // Fallback for a view without GPU scatter or a selected, fully occluded row.
        // Visible rows use the actual pair published by this frame's camera scatter.
        if (entry->lodCount > 1)
        {
            const auto force = m_Services.ResolveViewForceLOD(m_ViewId);
            const auto height = m_Services.Views().GetViewWorldViewportHeight(m_ViewId);
            const auto projection = ViewLodPolicy::Projection(m_Camera);
            if (force != UINT32_MAX)
                level = std::min(force, entry->lodCount - 1);
            else if (height && projection.ScaleY > 0)
            {
                const auto center = Rendering::SectorLocalPointRelativeTo(
                    row.boundingCenter, row.sectorPacked[0], row.sectorPacked[1], CameraRenderOriginSector(m_Camera));
                const float distance = (center - CameraEyeRelativeToOrigin(m_Camera)).Length();
                const float bias = row.lodBias + m_Services.GetViewLodPolicy().GetGlobalBias();
                const float pixels = projection.Coverage(row.boundingRadius, distance) * std::exp2(bias) *
                                     (0.5f * static_cast<float>(height));
                level = ViewLodPolicy::LevelAtRadius(scene->GetMeshes()[row.meshIndex], pixels, height,
                                                     m_Services.ComputeViewSseScales(m_ViewId));
            }
        }
        const auto* material = m_Services.Materials().FindMaterialByGpuIndex(row.materialIndex);
        if (!material)
            return false;

        draw.PlantInstance = plantInstance;
        draw.Instances = scene->GetInstanceBuffer();
        if (const auto* streams = m_Services.GetDrawStreamBuilder())
        {
            const auto history = streams->GetRenderedHistoryForRead(m_ViewId);
            if (history.IsValid() && plantInstance < history.Bytes / sizeof(uint32))
            {
                draw.RenderedLevels = history.Buffer;
                draw.ImpostorOwners = scene->GetImpostorOwnerBuffer();
            }
        }
        draw.ViewProjectionModel = m_Camera.viewProjRel;
        for (size_t i = 0; i < draw.OriginSector.size(); ++i)
            draw.OriginSector[i] = m_Camera.renderOriginSector[i];
        if (Rendering::HasFlag(entry->vertexFlags, Rendering::VertexAttributeFlags::HasColor))
            draw.Colors = bindings.colorVB;
        if (Rendering::HasFlag(entry->vertexFlags, Rendering::VertexAttributeFlags::HasUV1))
            draw.UV1 = bindings.uv1VB;

        Mathematics::Vector4 strength{};
        Mathematics::Vector4 params{};
        material->GetVector(HashStringId("windStrength"), &strength.x, 4);
        material->GetVector(HashStringId("windParams"), &params.x, 4);
        draw.Surface.WindStrength = {strength.x, strength.y, strength.z, strength.w};
        draw.Surface.WindParams = {params.x, params.y, params.z, params.w};
        draw.PlantMotion = material->GetFloat(HashStringId("plantMotion"));
        draw.PlantFlags = (material->GetFloat(HashStringId("useSceneWindVolumes"), 1) > 0.5f ? 1u : 0u) |
                          (material->GetFloat(HashStringId("allowRootPin")) > 0.5f && draw.Colors.IsValid() ? 2u : 0u) |
                          (draw.UV1.IsValid() ? 4u : 0u) | (material->IsAlbedoCoverageKept() ? 8u : 0u);
        draw.Surface.AlphaCutoff = 0;
        if (material->GetAlphaMode() == MaterialAlphaMode::Mask)
        {
            draw.Surface.AlphaTexture = material->GetTexture(HashStringId("albedoMap"));
            draw.Surface.AlphaCutoff = material->GetFloat(HashStringId("alphaCutoff"), 0.5f);
            Mathematics::Vector4 base{};
            if (material->GetVector(HashStringId("baseColor"), &base.x, 4))
                draw.LeafOpacity = base.w;
        }
        if (!draw.Surface.AlphaTexture.IsValid())
            draw.Surface.AlphaTexture = m_Services.Textures().GetDefaultWhiteTexture();
        draw.PlantSampler = m_Services.Textures().GetSampler(material->GetSamplerPreset());
    }

    draw.CoreVertices = bindings.coreVB;
    draw.Joints = bindings.jointsVB;
    draw.Weights = bindings.weightsVB;
    draw.Indices = bindings.indexBuffer;
    draw.IndexType = entry->indexType;
    auto appendRange = [&](const Rendering::MeshGPUEntry& mesh, uint32 lod) {
        const auto range = mesh.DrawForLod(lod);
        draw.IndexCount = range.IndexCount;
        draw.FirstIndex = range.FirstIndex;
        draw.VertexOffset = static_cast<int32_t>(range.VertexOffset);
        m_Draws.push_back(draw);
    };
    if (!draw.RenderedLevels.IsValid())
    {
        appendRange(*entry, level);
        return true;
    }

    const auto& mesh = m_Services.GetGPUScene()->GetMeshes()[entry->gpuMeshIndex];
    const bool linked = (mesh.lodFlags & Rendering::kGPUMeshLodImpostorBit) && mesh.impostorCard;
    const uint32 flags = draw.PlantFlags | 16u | (linked && draw.ImpostorOwners.IsValid() ? 128u : 0u);
    for (uint32 lod = 0; lod < std::max(1u, entry->lodCount); ++lod)
    {
        draw.PlantFlags = flags | (lod == level ? 32u : 0u) | (lod << 8u);
        appendRange(*entry, lod);
    }
    if (!linked || !(mesh.impostorCard & Rendering::kGPUMeshImpostorPrimaryBit))
        return true;

    const auto* stage = m_Services.GetFeature<ImpostorStage>();
    const auto* strips = stage ? m_Meshes.Find(stage->CardMesh()) : nullptr;
    const auto* card = m_Services.Materials().FindMaterialByGpuIndex(
        (mesh.impostorCard & Rendering::kGPUMeshImpostorMaterialMask) - 1u);
    if (!strips || !card || !m_Meshes.TryGetDrawableBindings(*strips, bindings))
        return true;
    Mathematics::Vector4 atlas{}, bounds{}, wind{}, params{};
    if (!card->GetVector(HashStringId("impostorAtlas"), atlas.v, 4) ||
        !card->GetVector(HashStringId("impostorBounds"), bounds.v, 4))
        return true;
    card->GetVector(HashStringId("windStrength"), wind.v, 4);
    card->GetVector(HashStringId("windParams"), params.v, 4);
    draw.Surface.AlphaTexture = card->GetTexture(HashStringId("albedoMap"));
    draw.StripTable = card->GetTexture(HashStringId("emissiveMap"));
    draw.PlantSampler = m_Services.Textures().GetSampler(card->GetSamplerPreset());
    draw.CoreVertices = bindings.coreVB;
    draw.Indices = bindings.indexBuffer;
    draw.IndexType = strips->indexType;
    draw.UV1 = {};
    draw.Colors = {};
    // Card interpretation of the 128-byte push (outline_plant_push.glsl).
    draw.Surface.WindParams = bounds;
    draw.Surface.WindStrength = wind;
    draw.Surface.AlphaCutoff = params.w;
    draw.LeafOpacity = params.x;
    draw.PlantMotion = params.z;
    const uint32 frameSize = static_cast<uint32>(card->GetFloat(HashStringId("impostorSilhouetteFrameSize")));
    draw.PlantFlags = (card->GetFloat(HashStringId("useSceneWindVolumes")) > 0.5f ? 1u : 0u) | 16u | 64u |
                      (static_cast<uint32>(atlas.x) << 8u) | (static_cast<uint32>(atlas.y + 1) << 16u) |
                      (static_cast<uint32>(atlas.w) << 18u) | (frameSize << 22u);
    appendRange(*strips, 0);
    return true;
}

bool OutlineMaskDrawBuilder::AppendMeshRenderer(ECS::EntityHandle entity, const Components::WorldTransform& transform)
{
    const auto* renderer = m_World.GetComponent<Components::MeshRenderer>(entity);
    if (!renderer || !m_World.IsComponentEnabled(entity, ECS::GetComponentTypeId<Components::MeshRenderer>()))
        return false;
    return AppendMesh(entity, transform, renderer->meshGpuHandleId, true);
}

std::vector<Rendering::Passes::OutlineMaskDraw> OutlineMaskDrawBuilder::TakeDraws()
{
    return std::move(m_Draws);
}

} // namespace GameEngine::Engine::Renderer
