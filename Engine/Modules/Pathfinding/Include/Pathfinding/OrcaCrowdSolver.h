#pragma once

#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <span>
#include <vector>

namespace GameEngine::Pathfinding
{

/// Agent state and avoidance settings for the 2D XZ reciprocal velocity obstacle solver.
struct OrcaAgent
{
    uint64 Id = 0;
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 Velocity{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 PreferredVelocity{0.0f, 0.0f, 0.0f};
    float32 Radius = 0.5f;
    float32 MaxSpeed = 4.0f;
    /// Maximum velocity change per second. Values <= 0 allow instantaneous velocity changes up to MaxSpeed.
    float32 MaxAcceleration = 16.0f;
    float32 NeighborDistance = 10.0f;
    uint32 MaxNeighbors = 16;
    /// Lookahead horizon in seconds for agent-to-agent collision avoidance.
    float32 TimeHorizon = 2.5f;
    /// Lookahead horizon in seconds for agent-to-obstacle collision avoidance.
    float32 TimeHorizonObstacle = 1.5f;
    /// Relative share of avoidance responsibility (0 = yields nothing, 0.5 = symmetric, 1 = takes full avoidance).
    float32 AvoidanceWeight = 0.5f;
};

/// Two-sided static obstacle line segment projected onto the XZ plane.
struct OrcaObstacleSegment
{
    Mathematics::Vector3 Start{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 End{0.0f, 0.0f, 0.0f};
};

/// Clean-room 2D XZ reciprocal velocity obstacle (half-plane linear program) crowd solver.
class OrcaCrowdSolver
{
public:
    /// Computes collision-free XZ velocities for every agent without mutating positions.
    /// Vertical (Y) velocity components are preserved from each agent's input velocity.
    static void ComputeVelocities(std::span<const OrcaAgent> agents,
                                  std::span<const OrcaObstacleSegment> obstacles,
                                  float32 dt,
                                  std::vector<Mathematics::Vector3>& outVelocities);

    /// Solves one avoidance step, updates each agent's Velocity, and integrates XZ Position by `dt`.
    static void SolveStep(std::span<OrcaAgent> agents,
                          std::span<const OrcaObstacleSegment> obstacles,
                          float32 dt);
};

} // namespace GameEngine::Pathfinding
