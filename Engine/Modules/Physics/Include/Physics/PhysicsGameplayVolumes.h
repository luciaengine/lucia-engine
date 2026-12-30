#pragma once

#include "Mathematics/Vector3.h"
#include "Physics/PhysicsTypes.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <string>
#include <vector>

namespace GameEngine::Physics
{

enum class LaunchArcChoice : uint8
{
    LowArc = 0,
    HighArc,
};

struct LaunchSolution
{
    bool Reachable = false;
    Vector3 InitialVelocity{};
    float32 FlightTimeSeconds = 0.0f;
    float32 RequiredSpeed = 0.0f;
    std::string Diagnostic;
};

struct AreaEffectorVolume
{
    Vector3 Center{};
    Vector3 HalfExtents{2.0f, 2.0f, 2.0f};
    Vector3 ForceDirection{0.0f, 1.0f, 0.0f};
    float32 ForceMagnitude = 10.0f;
    float32 Drag = 0.0f;
    bool UseRadialFalloff = false;

    bool Contains(const Vector3& point) const;
    Vector3 ComputeAcceleration(const Vector3& point, const Vector3& velocity, float32 mass) const;
};

struct SurfaceEffectorVolume
{
    Vector3 TangentDirection{0.0f, 0.0f, 1.0f};
    float32 TargetSpeed = 3.0f;
    float32 Acceleration = 15.0f;

    Vector3 ComputeConveyorVelocityDelta(const Vector3& currentVelocity, float32 deltaTime) const;
};

struct SurfaceMaterialEntry
{
    float32 Friction = 0.5f;
    float32 Restitution = 0.1f;
    std::string Tag;
};

/// Maps mesh submesh indices and terrain layer indices to physics materials.
class PhysicsMaterialMap
{
  public:
    void SetSubmeshMaterial(uint32 submeshIndex, SurfaceMaterialEntry material);
    void SetTerrainLayerMaterial(uint32 layerIndex, SurfaceMaterialEntry material);
    SurfaceMaterialEntry ResolveSubmesh(uint32 submeshIndex, const SurfaceMaterialEntry& fallback = {}) const;
    SurfaceMaterialEntry ResolveTerrainLayer(uint32 layerIndex, const SurfaceMaterialEntry& fallback = {}) const;

  private:
    FlatMap<uint32, SurfaceMaterialEntry> m_Submeshes;
    FlatMap<uint32, SurfaceMaterialEntry> m_TerrainLayers;
};

/// Solves a launch velocity that lands on `target` in exactly `flightTimeSeconds`.
LaunchSolution SolveLaunchByFlightTime(const Vector3& origin,
                                       const Vector3& target,
                                       float32 flightTimeSeconds,
                                       const Vector3& gravity = Vector3(0.0f, -9.81f, 0.0f));

/// Solves a launch velocity with fixed `launchSpeed` (low or high arc), reporting if target is out of reach.
LaunchSolution SolveLaunchBySpeed(const Vector3& origin,
                                  const Vector3& target,
                                  float32 launchSpeed,
                                  LaunchArcChoice choice = LaunchArcChoice::LowArc,
                                  float32 gravityMagnitude = 9.81f);

/// Samples predicted ballistic trajectory points under constant gravity.
std::vector<Vector3> PredictTrajectory(const Vector3& origin,
                                       const Vector3& initialVelocity,
                                       float32 durationSeconds,
                                       uint32 sampleCount = 16,
                                       const Vector3& gravity = Vector3(0.0f, -9.81f, 0.0f));

} // namespace GameEngine::Physics
