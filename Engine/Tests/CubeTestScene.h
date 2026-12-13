#pragma once

#include "Components/Rendering/MeshRenderer.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MaterialSystem.h"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ViewReadbackUtils.h"
#include "Mathematics/HalfFloat.h"
#include "Rendering/Materials/MaterialBuildContext.h"
#include "Rendering/Materials/MaterialDocument.h"

#include <cstring>
#include <filesystem>

namespace GameEngine::Testing
{
/// Registers a default PBR material with a synchronous compile, so its pipeline exists before the first frame.
/// The null GUID when the material does not compile.
inline GUID RegisterCubeMaterial(Engine::Renderer::RenderServices& services, const std::filesystem::path& shaderDir)
{
    Rendering::MaterialBuildContext build{};
    build.AdapterShaderDir = shaderDir;
    build.CacheRoot = std::filesystem::temp_directory_path() / "ge_staging_view_cache";
    build.IncludeDirs = {shaderDir};
    services.Materials().SetMaterialBuildContext(build);
    const GUID materialGuid = GUID::Generate();
    const Engine::Renderer::Material* material = services.Materials().RegisterMaterialFromDocument(
        materialGuid, MaterialDocument::CreateDefaultPBR("Test.Cube"), Rendering::MaterialKeyword::None,
        Engine::Renderer::MaterialSystem::BaseCompileMode::Synchronous);
    if (!material || !material->GetGraphicsPipelineId().IsValid())
        return GUID{};
    return materialGuid;
}

/// Spawns the primitive cube with `transform` on the default render layer, with no shadow.
inline ECS::EntityHandle SpawnCube(Engine::Renderer::RenderServices& services, ECS::World& world,
                                   const GUID& materialGuid, const Components::Transform& transform = {})
{
    const ECS::EntityHandle cube = world.CreateEntity();
    Components::MeshRenderer renderer = Engine::Renderer::PrimitiveGenerator::MakePrimitiveMeshRenderer(
        &services, Engine::Renderer::PrimitiveGenerator::CubeGuid(), materialGuid);
    renderer.RenderLayers = Rendering::RenderLayerMask::Default();
    renderer.shadowCasting = Components::ShadowCasting::Off;
    world.AddComponentImmediate(cube, renderer);
    world.AddComponentImmediate(cube, Engine::Renderer::PrimitiveGenerator::MakePrimitiveLocalBounds(
                                          &services, Engine::Renderer::PrimitiveGenerator::CubeGuid()));
    world.AddComponentImmediate(cube, transform);
    world.ProcessCommands();
    return cube;
}

/// A channel of an RGBA16F readback. Row 0 is the first row in memory.
inline float HalfAt(const Rendering::ViewReadbackResult& image, uint32_t x, uint32_t y, uint32_t channel)
{
    uint16_t bits = 0;
    std::memcpy(&bits, image.pixels.data() + ((y * image.width + x) * 4 + channel) * sizeof(uint16_t), sizeof(bits));
    return Mathematics::HalfToFloat(bits);
}
} // namespace GameEngine::Testing
