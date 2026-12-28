#pragma once

// Two-way Physics <-> Snow coupling system for dynamic rigid bodies and wheeled/tracked vehicles.
// Snow cushion/drag/plowing adapted from dxu/wobble-fx (snow/docs/world/ball.mjs, MIT License,
// Copyright (c) 2026 dxu). See THIRD_PARTY_NOTICES.md.

#include "ECS/ECS.h"
#include "ECS/Systems.h"
#include "Engine/Weather/Snowpack.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "Types/FlatMap.h"

#include <array>
#include <vector>

namespace GameEngine::Components
{
struct WheeledVehicle;
}

namespace GameEngine::Engine
{
class SnowTrackField;
}

namespace GameEngine::Engine::Renderer
{

class RenderServices;

struct SnowContactResponse
{
    Mathematics::Vector3 Force{};
    Mathematics::Vector3 NextVelocity{};
    bool ImpactSplash = false;
};

struct SnowWheelContact
{
    Mathematics::Vector3 WorldPosition{};
    float32 SweepRadius = 0.14f;
    float32 WheelRadius = 0.35f;
};

/// @brief Applies two-way coupling between dynamic physics bodies / wheeled vehicles and the
///        persistent snow track field + 3D powder plume simulation. Strictly zero-cost when
///        no global SnowEffect is active.
class SnowPhysicsSystem : public ECS::ISystem
{
public:
    explicit SnowPhysicsSystem(RenderServices* services) : m_Services(services) {}
    const char* GetName() const override { return "SnowPhysicsSystem"; }
    void Update(ECS::World& world, float32 deltaSeconds) override;

    /// @brief Computes upward quadratic cushion force, vertical damping, and compaction-scaled horizontal drag.
    static SnowContactResponse ComputeContactResponse(float32 depthMeters, float32 bodyRadiusMeters,
                                                      float32 compaction01, float32 baseSnowHeightMeters,
                                                      const Mathematics::Vector3& velocity,
                                                      float32 massKg, float32 deltaSeconds);

    /// @brief Computes world-space wheel positions matching PhysicsAdvancedSyncSystem's chassis layout.
    static std::vector<SnowWheelContact> ComputeVehicleWheelContacts(const Components::WheeledVehicle& vehicle,
                                                                     const Mathematics::WorldPosition& chassisPos,
                                                                     const Mathematics::Quaternion& chassisRot);

    /// @brief Pure ECS+field step usable from unit tests without a GPU device.
    void StepWorld(ECS::World& world, float32 deltaSeconds, float32 baseSnowHeight,
                   SnowTrackField& trackField, SnowGPU& snowGpu,
                   std::vector<SnowPowderEvent>& outPowderEvents);

private:
    struct BodyHistory
    {
        Mathematics::Vector3 Position{};
        bool Initialized = false;
        bool WasInSnow = false;
        bool Seen = false;
    };
    struct VehicleHistory
    {
        std::array<Mathematics::Vector3, 8> WheelPositions{};
        uint32 WheelCount = 0u;
        bool Seen = false;
    };
    struct WorldHistory
    {
        FlatMap<ECS::EntityHandle, BodyHistory> Bodies;
        FlatMap<ECS::EntityHandle, VehicleHistory> Vehicles;
    };

    RenderServices* m_Services = nullptr;
    FlatMap<uint64, WorldHistory> m_Worlds;
};

} // namespace GameEngine::Engine::Renderer
