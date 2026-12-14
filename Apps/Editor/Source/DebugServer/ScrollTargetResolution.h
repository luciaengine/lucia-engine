#pragma once

#include "UI/UIElement.h"

namespace GameEngine
{
class ScrollView;

// The ScrollView an element addresses: the element itself when it is a
// ScrollView, else the first ScrollView at or below it. Docked panel content
// hangs off a Mount target owned by the docking model instead of off the
// mount node's children, so the walk follows mount targets. A mount whose
// target holds no ScrollView, and any element with none at or below it,
// resolves to nullptr.
ScrollView* ResolveScrollTarget(UIElement* element);
} // namespace GameEngine