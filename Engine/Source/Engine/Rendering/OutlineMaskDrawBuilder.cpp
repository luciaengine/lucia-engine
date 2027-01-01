#include "Engine/Rendering/OutlineMaskDrawBuilder.h"

#include "Components/Animation/SkeletonRef.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECSModules/Rendering/SkeletonStore.h"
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

        // Follow the camera slice's level scan, including the view override and
        // density budget. A handoff between levels draws one complete outline.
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
        draw.ViewProjectionModel = m_Camera.viewProjRel;
        for (size_t i = 0; i < draw.OriginSector.size(); ++i)
            draw.OriginSector[i] = m_Camera.renderOriginSector[i];
        if (Rendering::HasFlag(entry->vertexFlags, Rendering::VertexAttributeFlags::HasColor))
            draw.Colors = bindings.colorVB;
        if (Rendering::HasFlag(entry->vertexFlags, Rendering::VertexAttributeFlags::HasUV1))
            draw.UV1 = bindings.uv1VB;

        float strength[4]{};
        float params[4]{};
        material->GetVector(HashStringId("windStrength"), strength, 4);
        material->GetVector(HashStringId("windParams"), params, 4);
        draw.Surface.WindStrength = {strength[0], strength[1], strength[2], strength[3]};
        draw.Surface.WindParams = {params[0], params[1], params[2], params[3]};
        draw.PlantMotion = material->GetFloat(HashStringId("plantMotion"));
        draw.PlantFlags = (material->GetFloat(HashStringId("useSceneWindVolumes"), 1) > 0.5f ? 1u : 0u) |
                          (material->GetFloat(HashStringId("allowRootPin")) > 0.5f && draw.Colors.IsValid() ? 2u : 0u) |
                          (draw.UV1.IsValid() ? 4u : 0u) | (material->IsAlbedoCoverageKept() ? 8u : 0u);
        draw.Surface.AlphaCutoff = 0;
        if (material->GetAlphaMode() == MaterialAlphaMode::Mask)
        {
            draw.Surface.AlphaTexture = material->GetTexture(HashStringId("albedoMap"));
            draw.Surface.AlphaCutoff = material->GetFloat(HashStringId("alphaCutoff"), 0.5f);
            float base[4]{};
            if (material->GetVector(HashStringId("baseColor"), base, 4))
                draw.LeafOpacity = base[3];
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
    const auto range = entry->DrawForLod(level);
    draw.IndexCount = range.IndexCount;
    draw.FirstIndex = range.FirstIndex;
    draw.VertexOffset = static_cast<int32_t>(range.VertexOffset);
    m_Draws.push_back(draw);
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
