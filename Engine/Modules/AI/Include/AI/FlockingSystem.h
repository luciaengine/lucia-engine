#pragma once

#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace GameEngine::AI
{

inline constexpr uint32 kInvalidPerchIndex = std::numeric_limits<uint32>::max();

enum class BoidState : uint8
{
    Flying = 0,
    ApproachingPerch = 1,
    Perched = 2,
};

struct PerchPoint
{
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 Normal{0.0f, 1.0f, 0.0f};
    float32 Radius = 0.25f;
    uint64 OccupantId = 0; // 0 = unoccupied
};

// Spatial grid index for fast nearest-free-perch lookup and exclusive occupancy claims.
class PerchIndex
{
  public:
    explicit PerchIndex(float32 cellSizeMeters = 4.0f);

    void Clear();
    uint32 AddPerch(const Mathematics::Vector3& position,
                    const Mathematics::Vector3& normal = {0.0f, 1.0f, 0.0f},
                    float32 radius = 0.25f);

    uint32 FindNearestFreePerch(const Mathematics::Vector3& queryPosition,
                                float32 maxSearchRadius,
                                float32* outDistanceSq = nullptr) const;

    bool ClaimPerch(uint32 perchIndex, uint64 agentId);
    void ReleasePerch(uint32 perchIndex, uint64 agentId);
    void ReleaseAgent(uint64 agentId);

    const std::vector<PerchPoint>& GetPerches() const { return m_Perches; }
    size_t FreePerchCount() const;

  private:
    float32 m_CellSize = 4.0f;
    std::vector<PerchPoint> m_Perches;
};

struct FlockSettings
{
    float32 MinSpeed = 3.0f;
    float32 MaxSpeed = 8.0f;
    float32 MaxForce = 12.0f;

    float32 SeparationRadius = 1.6f;
    float32 NeighborRadius = 5.0f;

    float32 SeparationWeight = 1.8f;
    float32 AlignmentWeight = 1.0f;
    float32 CohesionWeight = 1.0f;

    float32 WindInfluence = 0.25f;
    float32 WanderStrength = 0.6f;

    Mathematics::Vector3 BoundsCenter{0.0f, 8.0f, 0.0f};
    Mathematics::Vector3 BoundsHalfExtents{20.0f, 6.0f, 20.0f};
    float32 BoundaryTurnWeight = 2.5f;

    float32 PerchSeekRadius = 6.0f;
    float32 PerchArriveDistance = 0.35f;
    float32 PerchDurationSeconds = 2.0f;
    float32 PerchCooldownSeconds = 4.0f;
};

struct BoidAgent
{
    uint64 Id = 1;
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 Velocity{0.0f, 0.0f, 1.0f};
    BoidState State = BoidState::Flying;
    uint32 ClaimedPerch = kInvalidPerchIndex;
    float32 StateTimer = 0.0f;
    float32 CooldownTimer = 0.0f;
    bool AllowPerching = true;
};

// Spatial-hashed Reynolds boids solver with aerodynamic wind coupling and perch landing/takeoff.
class FlockSimulation
{
  public:
    explicit FlockSimulation(const FlockSettings& settings = {});

    void ClearAgents();
    uint64 AddAgent(const Mathematics::Vector3& position,
                    const Mathematics::Vector3& velocity,
                    bool allowPerching = true);

    void Step(float32 dt, const Mathematics::Vector3& windVelocity = {0.0f, 0.0f, 0.0f});

    FlockSettings& Settings() { return m_Settings; }
    const FlockSettings& Settings() const { return m_Settings; }

    PerchIndex& Perches() { return m_Perches; }
    const PerchIndex& Perches() const { return m_Perches; }

    const std::vector<BoidAgent>& GetAgents() const { return m_Agents; }
    std::vector<BoidAgent>& GetMutableAgents() { return m_Agents; }

  private:
    FlockSettings m_Settings;
    PerchIndex m_Perches;
    std::vector<BoidAgent> m_Agents;
    uint64 m_NextAgentId = 1;
    float32 m_ElapsedTime = 0.0f;
};

} // namespace GameEngine::AI
