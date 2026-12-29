#pragma once

#include "ECS/ECS.h"
#include "ECS/Systems.h"
#include "Engine/Rendering/ShadowCasterChanges.h"
#include "FireSimulationComponent.h"
#include "FireSpreadGrid.h"

#include <cstdint>
#include <memory>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace GameEngine
{
struct Mesh;
}

namespace GameEngine::Engine::Renderer
{
class RenderServices;
class ShadowCasterChangeStage;
}

namespace GameEngine::FireSimulation
{

inline constexpr std::string_view kProceduralProviderId = "FireSimulation";

struct ActiveFireStats
{
    std::uint32_t BurningCellCount = 0u;
    std::uint32_t BurnedOutCellCount = 0u;
    float TotalFuel = 0.0f;
    float TotalHeat = 0.0f;
    float TotalSmoke = 0.0f;
    std::uint64_t TotalEmberHops = 0u;
    std::uint64_t TickCount = 0u;
    std::uint32_t FlameInstanceCount = 0u;
    std::uint32_t SmokeInstanceCount = 0u;
    std::uint32_t EmberEventCount = 0u;
    std::uint64_t GeometryRevision = 0u;
    std::uint64_t ComponentHash = 0u;
    std::uint32_t VertexCount = 0u;
    std::uint32_t IndexCount = 0u;
};

// Computes a stable hash of the authored simulation and flame-plume parameters.
std::uint64_t HashFireSimulationComponent(const Components::FireSimulation& comp) noexcept;

// Translates authored component fields into a FireSpreadGrid configuration.
FireSpreadConfig BuildFireSpreadConfig(const Components::FireSimulation& comp) noexcept;

// Ticks a 60 Hz double-buffered FireSpreadGrid per FireSimulation entity, builds a live 3D
// flame/ember plume Mesh, and submits it through ProceduralMeshInstanceService.
class FireSimulationSystem : public ECS::ISystem
{
public:
    explicit FireSimulationSystem(Engine::Renderer::RenderServices* renderServices = nullptr);
    ~FireSimulationSystem() override = default;

    const char* GetName() const override { return "FireSimulation"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    void Update(ECS::World& world, float32 deltaTime) override;

    // Read-only snapshot query for tests and inspector diagnostics.
    static bool GetActiveFireStats(std::uint64_t worldId,
                                   ECS::EntityHandle entity,
                                   ActiveFireStats& outStats);
    static void ReleaseActiveFireStats(std::uint64_t worldId, ECS::EntityHandle entity);
    static void ClearActiveFireStats();

protected:
    bool HasScheduledWork(ECS::World& world) override;

private:
    struct EntityKey
    {
        std::uint64_t WorldId = 0u;
        std::uint64_t EntityBits = 0u;

        bool operator==(const EntityKey& other) const noexcept
        {
            return WorldId == other.WorldId && EntityBits == other.EntityBits;
        }
    };

    struct EntityKeyHash
    {
        std::size_t operator()(const EntityKey& k) const noexcept;
    };

    struct CachedFireEntity
    {
        FireSpreadGrid Grid;
        std::uint64_t ComponentHash = 0u;
        std::uint64_t GeometryRevision = 0u;
        std::shared_ptr<const Mesh> CpuMesh;
        std::vector<FireInstance> Flames;
        std::vector<FireInstance> Smoke;
        std::vector<EmberHopEvent> Embers;
        bool SeenThisFrame = false;
    };

    static void InitializeGridForPreset(FireSpreadGrid& grid,
                                        const Components::FireSimulation& comp);

    static std::shared_ptr<const Mesh> BuildFirePlumeMesh(
        const Components::FireSimulation& comp,
        const FireSpreadGrid& grid,
        const std::vector<FireInstance>& flames,
        const std::vector<EmberHopEvent>& embers);

    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
    std::shared_ptr<Engine::Renderer::ShadowCasterChangeStage> m_CasterChangeStage;
    std::vector<Engine::Renderer::ShadowCasterChangeSphere> m_ChangedCasters;
    std::unordered_map<EntityKey, CachedFireEntity, EntityKeyHash> m_Cache;
};

} // namespace GameEngine::FireSimulation
