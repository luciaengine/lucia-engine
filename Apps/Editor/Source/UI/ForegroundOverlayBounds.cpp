#include "UI/ForegroundOverlayBounds.h"

#include "UI/UIElement.h"

namespace GameEngine::Editor
{
void CollectForegroundOverlayBounds(UIElement* element, std::vector<Mathematics::Rect>& bounds)
{
    if (!element || !element->HasOverlayInSubtree())
        return;

    const auto& style = element->GetResolvedStyle();
    if (style.Layout.DisplayMode == DisplayMode::None || style.Visual.Opacity <= 0.0f)
        return;

    if (element->GetOverlayLayer() != OverlayLayer::None && style.Visual.Visible)
    {
        const auto rect = element->GetWindowRect();
        if (!rect.IsEmpty())
            bounds.push_back(rect);
    }

    for (const auto& child : element->GetChildren())
        CollectForegroundOverlayBounds(child.get(), bounds);
    CollectForegroundOverlayBounds(element->GetMountTarget(), bounds);
}
}
