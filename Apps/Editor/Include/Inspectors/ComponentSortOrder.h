#pragma once

#include "ECS/ECS.h"

namespace GameEngine::Editor
{

/// Returns the default Inspector section sort key for a component type.
/// Lower keys appear higher: leading traits (-1), core identity (0..20),
/// renderers/terrain/modifiers/camera/light (30..140), generic components (1000),
/// and physics components at the bottom (2000+).
int InspectorComponentSortKey(ECS::ComponentTypeId typeId);

} // namespace GameEngine::Editor
