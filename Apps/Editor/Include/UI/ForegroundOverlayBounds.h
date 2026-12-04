#pragma once

#include "Mathematics/Rect.h"

#include <vector>

namespace GameEngine
{
class UIElement;

namespace Editor
{
/// Window-space bounds of visible overlays that paint over native panel content.
void CollectForegroundOverlayBounds(UIElement* element, std::vector<Mathematics::Rect>& bounds);
}
}
