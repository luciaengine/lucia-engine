#pragma once
#include "ECS/Entity.h"
#include "Mathematics/WorldBounds.h"

namespace GameEngine::PathfindingECS
{

/// A box that Navigation::MarkDirty queued for the surface on Surface: its tiles rebake. Only X and Z are read.
struct NavigationDirtyBox
{
    ECS::EntityHandle Surface;
    Mathematics::WorldBounds Box;
};

} // namespace GameEngine::PathfindingECS
