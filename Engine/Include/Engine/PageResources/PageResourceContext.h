#pragma once

// Instance-owned container binding a page/script session (WebLibrary or native JS runtime) to an
// ECS World, RenderServices, and optional HostViews. Tracks every entity, mesh, material, texture,
// render target, and skin created through the context so stopping or reloading a script cleanly
// tears everything down without restarting the process.

#include "Core/EngineAPI.h"
#include "ECS/Entity.h"
#include "Engine/PageResources/PageReflection.h"
#include "Engine/PageResources/PageRenderResources.h"
#include "Engine/PageResources/PageSkins.h"
#include "Engine/PageResources/PageTextures.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine
{
class HostViews;
namespace Engine::Renderer
{
class RenderTargetTextures;
}
namespace ECS
{
class World;
}
} // namespace GameEngine

namespace GameEngine::PageResources
{

class PageResourceContext
{
public:
    GE_API explicit PageResourceContext(uint32_t namespaceId = 0);
    GE_API ~PageResourceContext();

    PageResourceContext(const PageResourceContext&) = delete;
    PageResourceContext& operator=(const PageResourceContext&) = delete;

    GE_API void Attach(ECS::World* world, Engine::Renderer::RenderServices* renderServices,
                       HostViews* hostViews = nullptr);
    /// Destroys all tracked entities in World (if valid), releases textures and meshes cleanly, and resets state.
    GE_API void Shutdown();

    bool IsAttached() const { return m_World != nullptr; }
    ECS::World* World() const { return m_World; }
    Engine::Renderer::RenderServices* GetRenderServices() const { return m_RenderServices; }
    HostViews* GetHostViews() const { return m_HostViews; }

    size_t OwnedEntityCount() const { return m_OwnedEntities.size(); }
    size_t MeshCount() const { return m_Resources.MeshCount(); }
    size_t MaterialCount() const { return m_Resources.MaterialCount(); }
    size_t TextureCount() const { return m_Textures.TextureCount(); }

    // Entities & transforms
    GE_API uint64_t CreateEntity(std::string_view call = "ge_entity_create");
    GE_API bool DestroyEntity(uint64_t entityId, std::string_view call = "ge_entity_destroy");
    GE_API int32_t GetEntityBounds(uint64_t entityId, float* outSixFloats, std::string_view call = "ge_entity_bounds");
    GE_API int32_t GetEntityChildren(uint64_t entityId, uint64_t* out, uint32_t capacity,
                                     std::string_view call = "ge_entity_children");
    GE_API bool SetEntityParent(uint64_t entityId, uint64_t parentId, std::string_view call = "ge_entity_parent");
    GE_API bool SetEntityBuiltinMesh(uint64_t entityId, std::string_view meshName,
                                     std::string_view call = "ge_entity_set_mesh");
    GE_API bool SetEntityRenderer(uint64_t entityId, uint32_t mesh, uint32_t material,
                                  std::string_view call = "ge_entity_set_renderer");
    GE_API bool SetTransforms(const uint64_t* entityIds, uint32_t count, const double* positions, const float* bases,
                              std::string_view call = "ge_transforms_set");

    // Meshes, materials, textures, render targets
    GE_API uint32_t CreateMesh(const PageMeshData& data, std::string_view call = "ge_mesh_create");
    GE_API bool DestroyMesh(uint32_t mesh, std::string_view call = "ge_mesh_destroy");
    GE_API uint32_t CreateMaterial(const PageMaterialParams& params, std::string_view call = "ge_material_create");
    GE_API bool UpdateMaterial(uint32_t material, const PageMaterialParams& params,
                               std::string_view call = "ge_material_update");
    GE_API bool DestroyMaterial(uint32_t material, std::string_view call = "ge_material_destroy");
    GE_API uint32_t CreateTexture(const PageTextureDesc& desc, const uint8_t* pixels, uint32_t byteCount,
                                  std::string_view call = "ge_texture_create");
    GE_API bool UpdateTexture(uint32_t texture, const uint8_t* pixels, uint32_t byteCount,
                              std::string_view call = "ge_texture_update");
    GE_API bool DestroyTexture(uint32_t texture, std::string_view call = "ge_texture_destroy");
    GE_API uint32_t CreateRenderTarget(const PageTextureDesc& desc,
                                       std::string_view call = "ge_render_target_create");
    GE_API bool ResizeRenderTarget(uint32_t texture, uint32_t width, uint32_t height,
                                   std::string_view call = "ge_render_target_resize");
    GE_API bool SetMaterialTexture(uint32_t material, uint32_t slot, uint32_t texture,
                                   const PageTextureSampling& sampling,
                                   std::string_view call = "ge_material_set_texture");

    // Skins & morph targets
    GE_API uint32_t CreateSkin(uint32_t jointCount, std::string_view call = "ge_skin_create");
    GE_API bool DestroySkin(uint32_t skin, std::string_view call = "ge_skin_destroy");
    GE_API bool SetSkinPose(uint32_t skin, const float* matrices, uint32_t jointCount,
                            std::string_view call = "ge_skin_set_pose");
    GE_API bool SetEntitySkin(uint64_t entityId, uint32_t skin, std::string_view call = "ge_entity_set_skin");
    GE_API bool SetEntityMorphWeights(uint64_t entityId, const float* weights, uint32_t count,
                                      std::string_view call = "ge_entity_set_morph_weights");

    // Reflected components & fields
    GE_API bool AddComponent(uint64_t entityId, uint64_t typeId, std::string_view call = "ge_component_add");
    GE_API bool RemoveComponent(uint64_t entityId, uint64_t typeId, std::string_view call = "ge_component_remove");
    GE_API int32_t HasComponent(uint64_t entityId, uint64_t typeId, std::string_view call = "ge_component_has");
    GE_API bool GetField(uint64_t entityId, uint64_t typeId, uint32_t fieldId, uint8_t* out, uint32_t outCapacity,
                         std::string_view call = "ge_field_get");
    GE_API bool SetField(uint64_t entityId, uint64_t typeId, uint32_t fieldId, const uint8_t* value,
                         uint32_t valueSize, std::string_view call = "ge_field_set");

    // Views
    GE_API bool RecordFrameView(uint64_t cameraEntityId, uint32_t target, uint32_t flags, const int32_t viewport[4],
                                const int32_t scissor[4], const float clear[4], uint32_t samples,
                                std::string_view call = "ge_frame_view");

    // Direct access for WebLibrary's existing query/tests
    PageRenderResources& Resources() { return m_Resources; }
    PageTextures& Textures() { return m_Textures; }
    PageSkins& Skins() { return m_Skins; }

private:
    bool ResolveEntity(uint64_t id, std::string_view call, ECS::EntityHandle& outEntity) const;
    void TrackEntity(ECS::EntityHandle entity);
    void UntrackEntity(ECS::EntityHandle entity);
    Engine::Renderer::RenderTargetTextures* EnsureRenderTargets();

    ECS::World* m_World = nullptr;
    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
    HostViews* m_HostViews = nullptr;

    std::unique_ptr<Engine::Renderer::RenderTargetTextures> m_OwnedTargets;
    PageRenderResources m_Resources;
    PageTextures m_Textures;
    PageSkins m_Skins;
    std::vector<ECS::EntityHandle> m_OwnedEntities;
    std::vector<ECS::EntityHandle> m_TransformScratch;
    std::vector<uint8_t> m_ComponentScratch;
};

} // namespace GameEngine::PageResources
