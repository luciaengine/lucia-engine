#pragma once

#include "Physics/PhysicsTypes.h"

#include <span>
#include <vector>

namespace GameEngine::Physics
{

struct GranularSettings
{
    float32 grainRadius = 0.05f;
    float32 friction = 0.6f;
    float32 restitution = 0.05f;
    float32 damping = 0.02f;
    uint32 substeps = 2;
    uint32 maxGrains = 8192;
};

struct GranularChuteEmitter
{
    Vector3 origin{};
    Vector3 direction{0.0f, -1.0f, 0.0f};
    float32 nozzleRadius = 0.2f;
    float32 speed = 1.0f;
    float32 emitRatePerSecond = 200.0f;
};

struct GranularPlaneCollider
{
    Vector3 normal{0.0f, 1.0f, 0.0f};
    float32 distance = 0.0f;
};

struct GranularBoxCollider
{
    Vector3 center{};
    Vector3 halfExtents{0.5f, 0.5f, 0.5f};
};

/// XPBD/DEM spatial-hashed granular particle solver for sand, gravel, and chute flows.
class GranularSystem
{
public:
    void Initialize(const GranularSettings& settings = {});
    void Clear();

    bool AddGrain(const Vector3& position, const Vector3& velocity = Vector3{});
    uint32 EmitFromChute(const GranularChuteEmitter& emitter, float32 deltaTime);

    void Step(float32 deltaTime,
              const Vector3& gravity,
              std::span<const GranularPlaneCollider> planes = {},
              std::span<const GranularBoxCollider> boxes = {});

    uint32 GrainCount() const { return static_cast<uint32>(m_Positions.size()); }
    float32 GetRadius() const { return m_Settings.grainRadius; }
    const std::vector<Vector3>& GetPositions() const { return m_Positions; }
    const std::vector<Vector3>& GetVelocities() const { return m_Velocities; }

private:
    void ResolveGrainCollisions(float32 substepDt);
    void ResolvePlaneColliders(std::span<const GranularPlaneCollider> planes);
    void ResolveBoxColliders(std::span<const GranularBoxCollider> boxes);

    GranularSettings m_Settings{};
    std::vector<Vector3> m_Positions;
    std::vector<Vector3> m_PrevPositions;
    std::vector<Vector3> m_Velocities;
    float32 m_EmitAccumulator = 0.0f;
    uint32 m_EmitCounter = 0;
};

} // namespace GameEngine::Physics
