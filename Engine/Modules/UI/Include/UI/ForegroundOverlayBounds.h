#pragma once

#include "Mathematics/Rect.h"

#include <vector>

namespace GameEngine
{
class UIElement;

namespace UI
{
/// Supplies the painted areas of an overlay whose layout box includes transparent space.
class IForegroundOverlayBounds
{
public:
    virtual ~IForegroundOverlayBounds() = default;
    virtual void AppendForegroundOverlayBounds(std::vector<Mathematics::Rect>& bounds) const = 0;
    virtual void AppendForegroundInputBounds(std::vector<Mathematics::Rect>&) const {}
};

/// Window-space bounds of visible overlays that paint over native panel content.
void CollectForegroundOverlayBounds(UIElement* root, const UIElement& nativeHost,
                                    std::vector<Mathematics::Rect>& bounds,
                                    std::vector<Mathematics::Rect>* inputBounds = nullptr);
}
}
