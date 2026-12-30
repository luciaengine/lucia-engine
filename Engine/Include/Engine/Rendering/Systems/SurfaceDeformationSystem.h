#pragma once

// Opt-in ECS coupling system driving SurfaceDeformationField for WheeledVehicle tires,
// CharacterController walkers, and dynamic PhysicsBody objects.

#include "ECS/ECS.h"
#include "ECS/Systems.h"
#include "Engine/Weather/MultiSurfaceDeformationField.h"
#include "Mathematics/Vector3.h"
#include "Types/FlatMap.h"

#include <array>
#include <memory>
#include <vector>

namespace GameEngine::Engine::Renderer
{

class RenderServices;

/// @brief Updates per-world SurfaceDeformationField instances for moving vehicles, characters,
///        and dynamic bodies, forwarding FX events and WeatherContactField ripple stamps.
///        Strictly zero-cost unless a world is explicitly enabled via EnableWorld.
class SurfaceDeformationSystem : public ECS::ISystem
{
public:
    explicit SurfaceDeformationSystem(RenderServices* services = nullptr);
    ~SurfaceDeformationSystem() override = default;

    const char* GetName() const override { return "SurfaceDeformationSystem"; }
    void Update(ECS::World& world, float32 deltaSeconds) override;

    /// @brief Enables and configures the unified surface field for @p worldId.
    SurfaceDeformationField& EnableWorld(uint64 worldId, const SurfaceDeformationConfig& config = {});
    void DisableWorld(uint64 worldId);
    bool IsWorldEnabled(uint64 worldId) const;

    SurfaceDeformationField* FindField(uint64 worldId);
    const SurfaceDeformationField* FindField(uint64 worldId) const;

    /// @brief Steps an enabled world directly (usable from unit tests without a GPU device).
    void StepWorld(ECS::World& world, float32 deltaSeconds);

    /// @brief Drains queued surface-matched FX events for @p worldId.
    uint32 ConsumeFxEvents(uint64 worldId, std::vector<SurfaceFxEvent>& outEvents);

private:
    struct VehicleHistory
    {
        std::array<Mathematics::Vector3, 8> WheelPositions{};
        uint32 WheelCount = 0u;
        bool Seen = false;
    };

    struct CharacterHistory
    {
        Mathematics::Vector3 LastPosition{};
        float32 StrideAccumMeters = 0.0f;
        bool LeftFootNext = false;
        bool Initialized = false;
        bool Seen = false;
    };

    struct BodyHistory
    {
        Mathematics::Vector3 LastPosition{};
        bool Initialized = false;
        bool Seen = false;
    };

    struct WorldEntry
    {
        std::unique_ptr<SurfaceDeformationField> Field;
        FlatMap<ECS::EntityHandle, VehicleHistory> Vehicles;
        FlatMap<ECS::EntityHandle, CharacterHistory> Characters;
        FlatMap<ECS::EntityHandle, BodyHistory> Bodies;
        std::vector<SurfaceFxEvent> FxBuffer;
        bool Enabled = false;
    };

    RenderServices* m_Services = nullptr;
    FlatMap<uint64, WorldEntry> m_Worlds;
};

} // namespace GameEngine::Engine::Renderer
