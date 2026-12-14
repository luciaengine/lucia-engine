#include "Engine/Rendering/OutlineMaskDrawBuilder.h"

#include "Components/Animation/SkeletonRef.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECSModules/Rendering/SkeletonStore.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Mathematics/Interpolation.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Geometry/VertexAttributeFlags.h"

#include <glm/glm.hpp>

namespace GameEngine::Engine::Renderer
{

OutlineMaskDrawBuilder::OutlineMaskDrawBuilder(ECS::World& world, RenderServices& services,
                                               const Rendering::CameraData& camera)
    : m_World(world), m_Meshes(services.GetMeshGPURegistry()), m_Camera(camera),
      m_WindTime(services.GetShaderAnimationTimeSeconds())
{
}

bool OutlineMaskDrawBuilder::AppendMesh(ECS::EntityHandle entity, const Components::WorldTransform& transform,
                                        uint64 meshGpuHandleId, bool allowSkinning,
                                        const Rendering::Passes::OutlineMaskSurface& surface)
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

    // The mask draws in the render-origin frame: the relative view projection times a model matrix whose translation
    // is the entity's position relative to the render origin. In sector (0,0,0) both are the full-world matrices.
    const glm::mat4 model = transform.ToMatrix4x4(ViewRelativePoint(m_Camera, transform.GetPosition())).GetGLM();
    draw.ViewProjectionModel = Mathematics::Matrix4x4(m_Camera.viewProjRel.GetGLM() * model);

    draw.CoreVertices = bindings.coreVB;
    draw.Joints = bindings.jointsVB;
    draw.Weights = bindings.weightsVB;
    draw.Indices = bindings.indexBuffer;
    draw.IndexType = entry->indexType;
    draw.IndexCount = entry->indexCount;
    draw.FirstIndex = entry->firstIndex;
    draw.VertexOffset = static_cast<int32_t>(entry->vertexOffset);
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
