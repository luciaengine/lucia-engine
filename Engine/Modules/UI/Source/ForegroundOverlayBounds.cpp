#include "UI/ForegroundOverlayBounds.h"

#include "UI/UIElement.h"

#include <algorithm>

namespace GameEngine::UI
{
namespace
{
void CollectDeferredOverlays(UIElement& element, std::vector<UIElement*>& overlays)
{
    const auto& style = element.GetResolvedStyle();
    if (!element.HasOverlayInSubtree() ||
        style.Layout.DisplayMode == DisplayMode::None || style.Visual.Opacity <= 0.0f)
        return;

    std::vector<UIElement*> children;
    for (const auto& child : element.GetChildren())
    {
        if (child->HasOverlayInSubtree())
            children.push_back(child.get());
    }
    std::stable_sort(children.begin(), children.end(), [](const UIElement* left, const UIElement* right) {
        return left->GetResolvedStyle().Layout.ZIndex < right->GetResolvedStyle().Layout.ZIndex;
    });
    for (auto* child : children)
    {
        const auto& childStyle = child->GetResolvedStyle();
        if (childStyle.Layout.DisplayMode == DisplayMode::None || childStyle.Visual.Opacity <= 0.0f)
            continue;
        if (child->GetOverlayLayer() != OverlayLayer::None)
            overlays.push_back(child);
        else
            CollectDeferredOverlays(*child, overlays);
    }
    if (auto* mount = element.GetMountTarget())
        CollectDeferredOverlays(*mount, overlays);
}
}

void CollectForegroundOverlayBounds(UIElement* root, const UIElement& nativeHost,
                                    std::vector<Mathematics::Rect>& bounds, std::vector<Mathematics::Rect>* inputBounds)
{
    if (!root || !root->HasOverlayInSubtree())
        return;

    // Follow the renderer's deferred order. Nested overlays join the end of the pending list.
    std::vector<UIElement*> overlays;
    CollectDeferredOverlays(*root, overlays);
    std::stable_sort(overlays.begin(), overlays.end(), [](const UIElement* left, const UIElement* right) {
        return left->GetOverlayLayer() < right->GetOverlayLayer();
    });
    for (size_t index = 0; index < overlays.size(); ++index)
        CollectDeferredOverlays(*overlays[index], overlays);

    auto aboveHost = overlays.begin();
    for (auto* ancestor = &nativeHost; ancestor; ancestor = ancestor->GetDfsParent())
    {
        const auto owner = std::find(overlays.begin(), overlays.end(), ancestor);
        if (owner != overlays.end())
        {
            aboveHost = owner + 1;
            break;
        }
    }

    for (auto entry = aboveHost; entry != overlays.end(); ++entry)
    {
        if (!(*entry)->GetResolvedStyle().Visual.Visible)
            continue;
        if (const auto* painted = dynamic_cast<const IForegroundOverlayBounds*>(*entry))
        {
            painted->AppendForegroundOverlayBounds(bounds);
            if (inputBounds)
                painted->AppendForegroundInputBounds(*inputBounds);
        }
        else if (const auto rect = (*entry)->GetWindowRect(); !rect.IsEmpty())
            bounds.push_back(rect);
    }
}
}
