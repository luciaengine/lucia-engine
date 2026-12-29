#pragma once

#include "IntertidalSession.h"

#include "ECS/Entity.h"
#include "ECS/Systems.h"
#include "Engine/Rendering/RenderServices.h"
#include "Mathematics/Vector3.h"

#include <atomic>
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

struct IntertidalSeaLevelObject
{
    std::uint64_t EntityKey = 0u;
    Mathematics::Vector3 PositionW{};
    float Radius = 1.0f;
};

struct IntertidalAutoPocketCluster
{
    std::uint64_t AnchorEntityKey = 0u;
    Mathematics::Vector3 CenterW{};
    float Radius = 1.0f;
    float PocketScale = 5.0f;
};

// Deterministically groups distant sea-level objects outside the primary WholeOcean pocket
// into up to maxAutoPockets world-anchored 3D simulation clusters.
std::vector<IntertidalAutoPocketCluster> ComputeAutoPocketClusters(
    const std::vector<IntertidalSeaLevelObject>& seaLevelObjects,
    const Mathematics::Vector3& primaryPocketPos,
    float primaryScale,
    std::size_t maxAutoPockets = 3u);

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

struct IntertidalSurfaceSample
{
    float HeightY = 0.0f;
    Mathematics::Vector3 Normal{0.0f, 1.0f, 0.0f};
    Mathematics::Vector3 Velocity{0.0f, 0.0f, 0.0f};
    float SubmergedDepth = 0.0f;
    bool IsUnderwater = false;
};

// Queries the active WholeOcean or SceneIntersection entity's wave surface at a world-space point
// for buoyancy, floating physics, audio, or underwater camera detection.
bool SampleOceanSurfaceWorld(ECS::World& world,
                             const Mathematics::Vector3& worldPos,
                             IntertidalSurfaceSample& outSample,
                             float simTimeOverride = -1.0e9f);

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

// Samples Lucia's active Components::OceanSurface (if present) so Intertidal can snap to its
// exact sea level, yield the open sea to it, and harmonize water/foam tint.
bool SampleSceneOcean(ECS::World& world,
                      float& outSeaLevelY,
                      Mathematics::Vector3& outDeepColorLinear,
                      Mathematics::Vector3& outFoamColorLinear,
                      float& outReflectionStrength);

// Harmonizes IntertidalSettings with Lucia's OceanSurface look while preserving rich detail.
void ApplySceneOceanLook(const Mathematics::Vector3& deepColorLinear,
                         const Mathematics::Vector3& foamColorLinear,
                         float reflectionStrength,
                         IntertidalSettings& settings) noexcept;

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
    bool HasScheduledWork(ECS::World& world) override;
    const char* GetName() const override { return "IntertidalWater"; }

    void Update(ECS::World& world, float32 deltaTime) override;
    void ClearAll();

private:
    struct AutoPocketRuntime
    {
        std::shared_ptr<IntertidalSession> Session;
        std::shared_ptr<std::mutex> SessionMutex;
        std::shared_ptr<std::atomic<bool>> RenderedFlag;
        std::uint32_t IdleFrames = 0u;
        std::unordered_map<std::uint64_t, Mathematics::Vector3> PrevObstaclePositions;
        Mathematics::Vector3 PocketWorldPos{};
        float PocketScale = 1.0f;
        bool HasInitShift = false;
        bool InitFailed = false;
    };

    struct EntityRuntime
    {
        std::shared_ptr<IntertidalSession> Session;
        std::shared_ptr<std::mutex> SessionMutex;
        std::unordered_map<std::uint64_t, Mathematics::Vector3> PrevObstaclePositions;
        std::unordered_map<std::uint64_t, Mathematics::Vector3> PrevWorldInteractorPos;
        std::unordered_map<std::uint64_t, AutoPocketRuntime> AutoPockets;
        std::uint32_t SeenStepNonce = 0u;
        std::uint32_t SeenRestartNonce = 0u;
        std::uint32_t SeenStirNonce = 0u;
        float ScriptedStirTtl = 0.0f;
        bool HasPocketPos = false;
        Mathematics::Vector3 PocketWorldPos{};
        bool InitFailed = false;
    };

    struct WorldEntityKey
    {
        std::uint64_t WorldId = 0u;
        std::uint64_t EntityKey = 0u;
        bool operator==(const WorldEntityKey& o) const noexcept
        {
            return WorldId == o.WorldId && EntityKey == o.EntityKey;
        }
    };

    struct WorldEntityKeyHash
    {
        std::size_t operator()(const WorldEntityKey& k) const noexcept
        {
            return static_cast<std::size_t>(k.WorldId * 11400714819323198485ULL) ^
                   static_cast<std::size_t>(k.EntityKey + 0x9E3779B97F4A7C15ULL);
        }
    };

    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
    std::unordered_map<WorldEntityKey, EntityRuntime, WorldEntityKeyHash> m_Entities;
};

} // namespace GameEngine::Intertidal
