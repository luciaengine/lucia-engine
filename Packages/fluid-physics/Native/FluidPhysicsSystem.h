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

namespace GameEngine::FluidPhysics
{

inline constexpr std::string_view kProceduralProviderId = "FluidPhysics";

/// Steps per-entity SPH, FLIP, GranularSoil, or StiffRod solvers during Extraction, builds a
/// 3D GameEngine::Mesh with smooth outward normals for the active mode, and submits it through
/// ProceduralMeshInstanceService.
class FluidPhysicsSystem : public ECS::ISystem
{
public:
    explicit FluidPhysicsSystem(Engine::Renderer::RenderServices* renderServices = nullptr);
    ~FluidPhysicsSystem() override = default;

    const char* GetName() const override { return "FluidPhysicsSystem"; }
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

} // namespace GameEngine::FluidPhysics
