#pragma once

#include "IntertidalSession.h"

#include "ECS/Entity.h"
#include "ECS/Systems.h"
#include "Engine/Rendering/RenderServices.h"
#include "Mathematics/Vector3.h"

#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace GameEngine::Components
{
struct IntertidalWater;
struct Transform;
}

namespace GameEngine::Rendering
{
class MeshGPURegistry;
}

namespace GameEngine::Intertidal
{
struct IntertidalSceneObstacle;
struct IntertidalSceneSdfInput;
struct IntertidalSettings;

struct IntertidalStirCommand
{
    Mathematics::Vector3 PositionZUp{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 VelocityZUp{0.0f, 0.0f, 0.0f};
    float Strength = 0.0f;
    float Radius = 0.07f;
    float TtlSeconds = 0.0f;
};

// Interactive Scene View stir overrides (thread-safe, keyed by worldId + entityKey).
void SetInteractiveStir(std::uint64_t worldId,
                        std::uint64_t entityKey,
                        const IntertidalStirCommand& stir);
void ClearInteractiveStir(std::uint64_t worldId,
                          std::uint64_t entityKey);

// Computes an automatic wake impulse from moving intersecting obstacles in Intertidal Z-up space.
bool ComputeMovingObstacleStir(
    const std::unordered_map<std::uint64_t, Mathematics::Vector3>& prevPositions,
    const std::vector<std::pair<std::uint64_t, IntertidalSceneObstacle>>& currentObstacles,
    float dtSeconds,
    IntertidalStirCommand& outStir);

// Builds the deterministic obstacle/terrain SDF bake input and content hash for a water entity.
// Uses resolved WorldTransform poses when available, skips disabled entities/renderers, extracts
// triangles for custom ModelAsset meshes (falling back to OBB/primitives), and keeps up to the
// 64 closest intersecting obstacles after broad-phase culling.
IntertidalSceneSdfInput BuildSceneSdfInput(ECS::World& world,
                                           const Rendering::MeshGPURegistry* meshRegistry,
                                           ECS::EntityHandle waterEntity,
                                           const Components::Transform& waterXf,
                                           const Components::IntertidalWater& comp);

// Samples the scene's active directional sun light and sky environment into IntertidalSettings.
// Normalizes physical Lux values against Lucia's reference sun unitless radiance so rotating,
// tinting, dimming, or disabling the scene Sun visibly updates the water.
void SampleSceneLighting(ECS::World& world,
                         const Components::Transform& waterXf,
                         IntertidalSettings& settings);

// Steps Components::IntertidalWater simulations once per entity per frame, extracts
// intersecting Lucia scene obstacles/terrain into the 3D SDF in SceneIntersection mode,
// and publishes active entities to IntertidalRenderFeature.
class IntertidalSystem : public ECS::ISystem
{
public:
    static constexpr ECS::SystemCadence Cadence = ECS::SystemCadence::Frame;
    static constexpr ECS::SystemTime Time = ECS::SystemTime::Real;
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::EditAndPlay;

    explicit IntertidalSystem(Engine::Renderer::RenderServices* renderServices = nullptr);
    ~IntertidalSystem() override;

    bool RequiresExclusiveUpdate() const override { return true; }
    const char* GetName() const override { return "IntertidalWater"; }

    void Update(ECS::World& world, float32 deltaTime) override;
    void ClearAll();

private:
    struct EntityRuntime
    {
        std::shared_ptr<IntertidalSession> Session;
        std::shared_ptr<std::mutex> SessionMutex;
        std::unordered_map<std::uint64_t, Mathematics::Vector3> PrevObstaclePositions;
        std::uint32_t SeenStepNonce = 0u;
        std::uint32_t SeenRestartNonce = 0u;
        std::uint32_t SeenStirNonce = 0u;
        float ScriptedStirTtl = 0.0f;
        bool InitFailed = false;
    };

    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
    std::unordered_map<std::uint64_t, EntityRuntime> m_Entities;
};

} // namespace GameEngine::Intertidal
