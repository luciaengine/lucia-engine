#pragma once

#include "ECS/ECS.h"
#include "ECS/Systems.h"
#include "Engine/Rendering/ShadowCasterChanges.h"

#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

namespace GameEngine::Engine::Renderer
{
class RenderServices;
class ShadowCasterChangeStage;
} // namespace GameEngine::Engine::Renderer

namespace GameEngine::GarmentCloth
{

inline constexpr std::string_view kProceduralProviderId = "GarmentCloth";

/// Steps per-entity GarmentClothSession simulations during Extraction, converts the deformed
/// cloth surface into a live GameEngine::Mesh with smooth normals, and submits it through
/// ProceduralMeshInstanceService.
class GarmentClothSystem : public ECS::ISystem
{
public:
    explicit GarmentClothSystem(Engine::Renderer::RenderServices* renderServices = nullptr);
    ~GarmentClothSystem() override = default;

    const char* GetName() const override { return "GarmentClothSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    bool HasScheduledWork(ECS::World& world) override;
    void Update(ECS::World& world, float32 deltaTime) override;

    static void ReleaseEntity(std::uint64_t worldId, ECS::EntityHandle entity);
    static void ClearWorld(std::uint64_t worldId);
    static void ClearAll();

private:
    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
    std::shared_ptr<Engine::Renderer::ShadowCasterChangeStage> m_CasterChangeStage;
    std::vector<Engine::Renderer::ShadowCasterChangeSphere> m_ChangedCasters;
};

} // namespace GameEngine::GarmentCloth
