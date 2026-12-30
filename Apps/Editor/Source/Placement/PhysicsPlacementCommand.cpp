#include "Placement/PhysicsPlacementCommand.h"

namespace GameEngine::Editor
{

PhysicsPlacementCommand::PhysicsPlacementCommand(std::vector<Physics::PlacementDelta> deltas,
                                                 ApplyFn applyTransform)
    : m_Deltas(std::move(deltas)), m_ApplyTransform(std::move(applyTransform))
{
}

bool PhysicsPlacementCommand::HasChanges() const
{
    for (const auto& d : m_Deltas)
    {
        if (d.Moved)
            return true;
    }
    return false;
}

void PhysicsPlacementCommand::Execute() const
{
    if (!m_ApplyTransform)
        return;
    for (const auto& d : m_Deltas)
    {
        if (d.Moved)
            m_ApplyTransform(d.EntityId, d.FinalPosition, d.FinalRotation);
    }
}

void PhysicsPlacementCommand::Undo() const
{
    if (!m_ApplyTransform)
        return;
    for (const auto& d : m_Deltas)
    {
        if (d.Moved)
            m_ApplyTransform(d.EntityId, d.InitialPosition, d.InitialRotation);
    }
}

} // namespace GameEngine::Editor
