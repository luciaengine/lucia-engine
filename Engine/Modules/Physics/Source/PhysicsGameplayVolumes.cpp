#include "Physics/PhysicsGameplayVolumes.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Physics
{

bool AreaEffectorVolume::Contains(const Vector3& point) const
{
    return std::fabs(point.x - Center.x) <= HalfExtents.x &&
           std::fabs(point.y - Center.y) <= HalfExtents.y &&
           std::fabs(point.z - Center.z) <= HalfExtents.z;
}

Vector3 AreaEffectorVolume::ComputeAcceleration(const Vector3& point, const Vector3& velocity, float32 mass) const
{
    if (!Contains(point) || mass <= 1e-6f)
        return Vector3{};

    float32 scale = 1.0f;
    if (UseRadialFalloff)
    {
        const float32 maxR = std::max({HalfExtents.x, HalfExtents.y, HalfExtents.z, 1e-4f});
        const float32 dist = (point - Center).Length();
        scale = Math::Clamp01(1.0f - dist / maxR);
    }

    const Vector3 dir = ForceDirection.NormalizeOrZero();
    return (dir * (ForceMagnitude * scale) - velocity * Drag) * (1.0f / mass);
}

Vector3 SurfaceEffectorVolume::ComputeConveyorVelocityDelta(const Vector3& currentVelocity, float32 deltaTime) const
{
    const Vector3 dir = TangentDirection.NormalizeOrZero();
    const float32 currentAlong = Vector3::Dot(currentVelocity, dir);
    const float32 diff = TargetSpeed - currentAlong;
    const float32 maxStep = std::max(0.0f, Acceleration * deltaTime);
    const float32 step = std::clamp(diff, -maxStep, maxStep);
    return dir * step;
}

void PhysicsMaterialMap::SetSubmeshMaterial(uint32 submeshIndex, SurfaceMaterialEntry material)
{
    m_Submeshes.InsertOrAssign(submeshIndex, std::move(material));
}

void PhysicsMaterialMap::SetTerrainLayerMaterial(uint32 layerIndex, SurfaceMaterialEntry material)
{
    m_TerrainLayers.InsertOrAssign(layerIndex, std::move(material));
}

SurfaceMaterialEntry PhysicsMaterialMap::ResolveSubmesh(uint32 submeshIndex, const SurfaceMaterialEntry& fallback) const
{
    const auto* found = m_Submeshes.Find(submeshIndex);
    return found ? *found : fallback;
}

SurfaceMaterialEntry PhysicsMaterialMap::ResolveTerrainLayer(uint32 layerIndex, const SurfaceMaterialEntry& fallback) const
{
    const auto* found = m_TerrainLayers.Find(layerIndex);
    return found ? *found : fallback;
}

LaunchSolution SolveLaunchByFlightTime(const Vector3& origin,
                                       const Vector3& target,
                                       float32 flightTimeSeconds,
                                       const Vector3& gravity)
{
    LaunchSolution sol{};
    if (flightTimeSeconds <= 1e-4f)
    {
        sol.Diagnostic = "Flight time must be greater than zero.";
        return sol;
    }

    const Vector3 disp = target - origin;
    sol.InitialVelocity = (disp - gravity * (0.5f * flightTimeSeconds * flightTimeSeconds)) * (1.0f / flightTimeSeconds);
    sol.FlightTimeSeconds = flightTimeSeconds;
    sol.RequiredSpeed = sol.InitialVelocity.Length();
    sol.Reachable = true;
    return sol;
}

LaunchSolution SolveLaunchBySpeed(const Vector3& origin,
                                  const Vector3& target,
                                  float32 launchSpeed,
                                  LaunchArcChoice choice,
                                  float32 gravityMagnitude)
{
    LaunchSolution sol{};
    const float32 g = std::max(1e-4f, std::fabs(gravityMagnitude));
    const float32 v = std::max(0.0f, launchSpeed);
    const Vector3 disp = target - origin;
    const Vector3 horiz(disp.x, 0.0f, disp.z);
    const float32 x = horiz.Length();
    const float32 y = disp.y;

    if (x < 1e-4f)
    {
        const float32 minSpeed = (y > 0.0f) ? std::sqrt(2.0f * g * y) : 0.0f;
        if (v < minSpeed)
        {
            sol.Diagnostic = "Target is straight above maximum launch height.";
            return sol;
        }
        sol.Reachable = true;
        sol.InitialVelocity = Vector3(0.0f, (y >= 0.0f) ? v : -v, 0.0f);
        sol.RequiredSpeed = v;
        sol.FlightTimeSeconds = (v + std::sqrt(std::max(0.0f, v * v - 2.0f * g * y))) / g;
        return sol;
    }

    const float32 v2 = v * v;
    const float32 v4 = v2 * v2;
    const float32 disc = v4 - g * (g * x * x + 2.0f * y * v2);
    if (disc < 0.0f)
    {
        sol.Diagnostic = "Target is out of reach for the configured launch speed.";
        return sol;
    }

    const float32 sqrtDisc = std::sqrt(disc);
    const float32 tanTheta = (choice == LaunchArcChoice::HighArc)
                                 ? ((v2 + sqrtDisc) / (g * x))
                                 : ((v2 - sqrtDisc) / (g * x));
    const float32 cosTheta = 1.0f / std::sqrt(1.0f + tanTheta * tanTheta);
    const float32 sinTheta = tanTheta * cosTheta;

    const Vector3 horizDir = horiz * (1.0f / x);
    sol.InitialVelocity = horizDir * (v * cosTheta) + Vector3(0.0f, v * sinTheta, 0.0f);
    sol.FlightTimeSeconds = x / std::max(1e-4f, v * cosTheta);
    sol.RequiredSpeed = v;
    sol.Reachable = true;
    return sol;
}

std::vector<Vector3> PredictTrajectory(const Vector3& origin,
                                       const Vector3& initialVelocity,
                                       float32 durationSeconds,
                                       uint32 sampleCount,
                                       const Vector3& gravity)
{
    std::vector<Vector3> pts;
    const uint32 count = std::max(2u, sampleCount);
    pts.reserve(count);
    for (uint32 i = 0; i < count; ++i)
    {
        const float32 t = durationSeconds * (static_cast<float32>(i) / static_cast<float32>(count - 1));
        pts.push_back(origin + initialVelocity * t + gravity * (0.5f * t * t));
    }
    return pts;
}

} // namespace GameEngine::Physics
