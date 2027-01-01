#pragma once

#include "ECS/ECS.h"
#include "Rendering/Passes/OutlineRenderer.h"
#include "Types/Types.h"

#include <vector>

namespace GameEngine
{
namespace ECS
{
class World;
}
namespace Components
{
struct WorldTransform;
}
namespace Rendering
{
struct CameraData;
class MeshGPURegistry;
} // namespace Rendering
} // namespace GameEngine

namespace GameEngine::Engine::Renderer
{
class RenderServices;

/// Turns the meshes of a world into the draws of an outline mask (Rendering::Passes::OutlineRenderer) for one camera.
class OutlineMaskDrawBuilder
{
  public:
    /// `camera` is the camera the mask draws for. It must outlive the builder.
    OutlineMaskDrawBuilder(ECS::World& world, RenderServices& services, const Rendering::CameraData& camera,
                           uint32 viewId = 0);

    /// Adds a draw of the GPU mesh `meshGpuHandleId` at `transform`. A skinned mesh takes the pose of `entity`'s
    /// skeleton when `allowSkinning`, else its bind pose. False when the mesh is not built or has no indices.
    bool AppendMesh(ECS::EntityHandle entity, const Components::WorldTransform& transform, uint64 meshGpuHandleId,
                    bool allowSkinning, const Rendering::Passes::OutlineMaskSurface& surface = {},
                    uint32 plantInstance = UINT32_MAX);

    /// Adds the draw of `entity`'s MeshRenderer when the entity has one and it is enabled.
    bool AppendMeshRenderer(ECS::EntityHandle entity, const Components::WorldTransform& transform);

    /// The draws added so far. The builder keeps no reference to them.
    std::vector<Rendering::Passes::OutlineMaskDraw> TakeDraws();

    /// Meshes that were skipped because their GPU mesh handle is 0 (not bound yet).
    uint32 UnboundMeshCount() const { return m_UnboundMeshes; }
    /// Meshes that were skipped because the registry does not hold their handle.
    uint32 UnknownMeshCount() const { return m_UnknownMeshes; }

  private:
    ECS::World& m_World;
    RenderServices& m_Services;
    Rendering::MeshGPURegistry& m_Meshes;
    const Rendering::CameraData& m_Camera;
    uint32 m_ViewId;
    float m_WindTime = 0.0f;
    std::vector<Rendering::Passes::OutlineMaskDraw> m_Draws;
    uint32 m_UnboundMeshes = 0;
    uint32 m_UnknownMeshes = 0;
};

} // namespace GameEngine::Engine::Renderer
