#pragma once

#include "Physics/PhysicsPlacementSolver.h"

#include <functional>
#include <vector>

namespace GameEngine::Editor
{

/// Wraps one edit-time physics placement gesture so it executes and undoes as a single history step.
class PhysicsPlacementCommand
{
  public:
    using ApplyFn = std::function<void(uint64 entityId,
                                       const Mathematics::Vector3& position,
                                       const Mathematics::Quaternion& rotation)>;

    PhysicsPlacementCommand(std::vector<Physics::PlacementDelta> deltas, ApplyFn applyTransform);

    bool HasChanges() const;
    void Execute() const;
    void Undo() const;
    const std::vector<Physics::PlacementDelta>& Deltas() const { return m_Deltas; }

  private:
    std::vector<Physics::PlacementDelta> m_Deltas;
    ApplyFn m_ApplyTransform;
};

} // namespace GameEngine::Editor
