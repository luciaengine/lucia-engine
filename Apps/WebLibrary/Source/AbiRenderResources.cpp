// Meshes, materials and textures a page makes from its own data: ge_mesh_create,
// ge_mesh_destroy, ge_material_create, ge_material_update, ge_material_destroy,
// ge_texture_create, ge_texture_update, ge_texture_destroy, ge_material_set_texture and
// ge_entity_set_renderer (Apps/WebLibrary/ts/src/abi.ts).

#include "AbiRenderResources.h"

#include "AbiEntities.h"
#include "AbiErrors.h"
#include "AbiLifecycle.h"
#include "AbiQuery.h"
#include "PageRenderResources.h"
#include "PageTextures.h"
#include "WebLibraryApplication.h"

#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshRenderer.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/RenderServices.h"

#include <emscripten/emscripten.h>

#include <string_view>

namespace GameEngine::WebLibrary
{

namespace
{

PageRenderResources g_Resources;
PageTextures g_Textures;

/// The renderer ge_create brings up; null before it and in a headless module.
Engine::Renderer::RenderServices* RunningRenderServices()
{
    WebLibraryApplication* application = GetRunningApplication();
    return application ? application->GetRenderServices() : nullptr;
}

} // namespace

void DropPageRenderResources()
{
    g_Resources.Clear();
    g_Textures.Clear();
}

} // namespace GameEngine::WebLibrary

using namespace GameEngine;
using namespace GameEngine::WebLibrary;

extern "C"
{

/// Registers a mesh from engine-space vertex arrays (PageMeshData has the layout); returns its
/// handle, or 0. The arrays are copied: the page may free them when the call returns.
EMSCRIPTEN_KEEPALIVE uint32_t ge_mesh_create(const float* positions, const float* normals, const float* texCoords,
                                             const float* tangents, const float* colors, uint32_t vertexCount,
                                             const uint32_t* indices, uint32_t indexCount)
{
    constexpr std::string_view kCall = "ge_mesh_create";
    const AbiCallScope scope(kCall);
    if (scope.Refused())
        return 0;
    const PageMeshData data{positions, normals, texCoords, tangents, colors, indices, vertexCount, indexCount};
    return g_Resources.CreateMesh(RunningRenderServices(), data, kCall);
}

/// Releases a mesh. Entities still bound to it stop drawing.
EMSCRIPTEN_KEEPALIVE int32_t ge_mesh_destroy(uint32_t mesh)
{
    constexpr std::string_view kCall = "ge_mesh_destroy";
    const AbiCallScope scope(kCall);
    if (scope.Refused())
        return kFailed;
    return g_Resources.DestroyMesh(RunningRenderServices(), mesh, kCall) ? kOk : kFailed;
}

/// Registers a material from a 64-byte PageMaterialParams block; returns its handle, or 0.
EMSCRIPTEN_KEEPALIVE uint32_t ge_material_create(const PageMaterialParams* params)
{
    constexpr std::string_view kCall = "ge_material_create";
    const AbiCallScope scope(kCall);
    if (scope.Refused())
        return 0;
    if (!params)
    {
        SetLastError("{} needs a parameter block.", kCall);
        return 0;
    }
    return g_Resources.CreateMaterial(RunningRenderServices(), *params, kCall);
}

/// Writes new values to a material; its shading, alpha mode, sidedness and vertex-color use stay.
EMSCRIPTEN_KEEPALIVE int32_t ge_material_update(uint32_t material, const PageMaterialParams* params)
{
    constexpr std::string_view kCall = "ge_material_update";
    const AbiCallScope scope(kCall);
    if (scope.Refused())
        return kFailed;
    if (!params)
    {
        SetLastError("{} needs a parameter block.", kCall);
        return kFailed;
    }
    return g_Resources.UpdateMaterial(RunningRenderServices(), material, *params, kCall) ? kOk : kFailed;
}

/// Uploads a texture from a 32-byte PageTextureDesc and its RGBA8 pixels; returns its handle, or 0.
/// The pixels are copied: the page may free them when the call returns.
EMSCRIPTEN_KEEPALIVE uint32_t ge_texture_create(const PageTextureDesc* desc, const uint8_t* pixels, uint32_t byteCount)
{
    constexpr std::string_view kCall = "ge_texture_create";
    const AbiCallScope scope(kCall);
    if (scope.Refused())
        return 0;
    if (!desc)
    {
        SetLastError("{} needs a texture description.", kCall);
        return 0;
    }
    return g_Textures.Create(RunningRenderServices(), *desc, pixels, byteCount, kCall);
}

/// Writes new pixels of the texture's size; the material slots that bind it sample them.
EMSCRIPTEN_KEEPALIVE int32_t ge_texture_update(uint32_t texture, const uint8_t* pixels, uint32_t byteCount)
{
    constexpr std::string_view kCall = "ge_texture_update";
    const AbiCallScope scope(kCall);
    if (scope.Refused())
        return kFailed;
    Engine::Renderer::RenderServices* renderServices = RunningRenderServices();
    bool replaced = false;
    if (!g_Textures.Update(renderServices, texture, pixels, byteCount, kCall, replaced))
        return kFailed;
    if (replaced)
        g_Resources.RebindTexture(*renderServices, texture, g_Textures.GpuTexture(texture, kCall));
    return kOk;
}

/// Releases a texture. The material slots that bind it return to their defaults.
EMSCRIPTEN_KEEPALIVE int32_t ge_texture_destroy(uint32_t texture)
{
    constexpr std::string_view kCall = "ge_texture_destroy";
    const AbiCallScope scope(kCall);
    if (scope.Refused())
        return kFailed;
    Engine::Renderer::RenderServices* renderServices = RunningRenderServices();
    if (!g_Textures.GpuTexture(texture, kCall).IsValid() || !RequireRenderer(renderServices, kCall))
        return kFailed;
    g_Resources.UnbindTexture(*renderServices, texture);
    return g_Textures.Destroy(renderServices, texture, kCall) ? kOk : kFailed;
}

/// Binds a texture to a material slot (PageTextureSlot), sampled as a 48-byte PageTextureSampling
/// block says; texture 0 clears the slot and ignores the block's values.
EMSCRIPTEN_KEEPALIVE int32_t ge_material_set_texture(uint32_t material, uint32_t slot, uint32_t texture,
                                                     const PageTextureSampling* sampling)
{
    constexpr std::string_view kCall = "ge_material_set_texture";
    const AbiCallScope scope(kCall);
    if (scope.Refused())
        return kFailed;
    if (!sampling)
    {
        SetLastError("{} needs a sampling block.", kCall);
        return kFailed;
    }
    Rendering::TextureHandle gpuTexture;
    if (texture != 0)
    {
        gpuTexture = g_Textures.GpuTexture(texture, kCall);
        if (!gpuTexture.IsValid())
            return kFailed;
    }
    return g_Resources.SetMaterialTexture(RunningRenderServices(), material, slot, texture, gpuTexture,
                                          *sampling, kCall)
               ? kOk
               : kFailed;
}

/// Releases a material. Unbind it from every entity first.
EMSCRIPTEN_KEEPALIVE int32_t ge_material_destroy(uint32_t material)
{
    constexpr std::string_view kCall = "ge_material_destroy";
    const AbiCallScope scope(kCall);
    if (scope.Refused())
        return kFailed;
    return g_Resources.DestroyMaterial(RunningRenderServices(), material, kCall) ? kOk : kFailed;
}

/// Makes the entity draw `mesh` with `material`: a MeshRenderer bound to the mesh and the mesh's
/// LocalBounds, replacing any it had. The entity keeps its shadow settings when it had a
/// MeshRenderer.
EMSCRIPTEN_KEEPALIVE int32_t ge_entity_set_renderer(uint32_t entityId, uint32_t mesh, uint32_t material)
{
    constexpr std::string_view kCall = "ge_entity_set_renderer";
    const AbiCallScope scope(kCall);
    if (scope.Refused())
        return kFailed;
    if (RefuseWhileQueryRuns(kCall))
        return kFailed;
    ECS::World* world = WorldForCall(kCall);
    ECS::EntityHandle entity;
    if (!world || !ResolveEntity(*world, entityId, kCall, entity))
        return kFailed;
    const GUID meshGuid = g_Resources.MeshGuid(mesh, kCall);
    const GUID materialGuid = meshGuid.IsNull() ? GUID::Null() : g_Resources.MaterialGuid(material, kCall);
    if (materialGuid.IsNull())
        return kFailed;
    Engine::Renderer::RenderServices* renderServices = RunningRenderServices();
    if (!renderServices)
    {
        SetLastError("{} needs the renderer that ge_create brings up.", kCall);
        return kFailed;
    }
    const Rendering::MeshGPUKey key{meshGuid, 0};
    const Rendering::MeshGPURegistry& meshes = renderServices->GetMeshGPURegistry();
    const auto* gpuEntry = meshes.FindByKey(key);
    if (!gpuEntry)
    {
        SetLastError("{}: the renderer no longer holds mesh {}.", kCall, mesh);
        return kFailed;
    }

    Components::MeshRenderer renderer{};
    if (const auto* previous = world->GetComponent<Components::MeshRenderer>(entity))
        renderer = *previous;
    renderer.meshId = 0;
    renderer.MeshNameId = 0;
    renderer.meshGpuHandleId = static_cast<uint64>(meshes.FindHandle(key));
    renderer.modelAssetGuid.Set(meshGuid);
    renderer.materialAssetGuid.Set(materialGuid);
    if (!world->HasComponent<Components::MeshRenderer>(entity))
        renderer.RenderLayers = Rendering::RenderLayerMask::Default();
    world->AddComponentImmediate(entity, renderer);

    Components::LocalBounds bounds{};
    bounds.Box = gpuEntry->bounds;
    world->AddComponentImmediate(entity, bounds);
    return kOk;
}

} // extern "C"
