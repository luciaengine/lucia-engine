#include <gtest/gtest.h>

#include "UI/Controls/DockOverlay.h"
#include "UI/Controls/Mount.h"
#include "UI/ForegroundOverlayBounds.h"
#include "UI/Internal/LayoutAccess.h"
#include "UI/UIElement.h"

namespace GameEngine
{
namespace
{
std::unique_ptr<UIElement> MakeOverlay(const Mathematics::Rect& rect, OverlayLayer layer)
{
    auto overlay = std::make_unique<UIElement>();
    UILayoutAccess::SetLastLayoutRect(*overlay, rect.X, rect.Y, rect.Width, rect.Height);
    overlay->SetOverlayLayer(layer);
    return overlay;
}
}

TEST(ForegroundOverlayBounds, FloatedNativePanelHasItsOwnPlaceInTheStack)
{
    UIElement nativePanel;
    UIElement root;
    const Mathematics::Rect behind{20, 20, 100, 100};
    const Mathematics::Rect owner{30, 30, 200, 200};
    const Mathematics::Rect inFront{40, 40, 100, 100};
    const Mathematics::Rect nested{50, 50, 20, 20};
    root.AddChild(MakeOverlay(behind, OverlayLayer::Modal));
    auto frame = MakeOverlay(owner, OverlayLayer::Modal);
    auto mount = std::make_unique<Mount>();
    mount->SetTarget(&nativePanel);
    frame->AddChild(std::move(mount));
    frame->AddChild(MakeOverlay(nested, OverlayLayer::Dropdown));
    root.AddChild(std::move(frame));
    root.AddChild(MakeOverlay(inFront, OverlayLayer::Modal));

    std::vector<Mathematics::Rect> bounds;
    UI::CollectForegroundOverlayBounds(&root, nativePanel, bounds);
    EXPECT_EQ(bounds, (std::vector{inFront, nested}));
}

TEST(ForegroundOverlayBounds, DockPreviewCoversOnlyItsPaintedZone)
{
    UIElement root;
    UILayoutAccess::SetLastLayoutRect(root, 20, 40, 400, 300);
    auto nativePanel = std::make_unique<UIElement>();
    auto* panel = nativePanel.get();
    root.AddChild(std::move(nativePanel));

    auto preview = std::make_unique<DockOverlay>();
    UILayoutAccess::SetLastLayoutRect(*preview, 20, 40, 400, 300);
    preview->SetOverlayLayer(OverlayLayer::DragPreview);
    preview->SetZones({{30, 50, 70, 30}});
    root.AddChild(std::move(preview));

    std::vector<Mathematics::Rect> bounds;
    UI::CollectForegroundOverlayBounds(&root, *panel, bounds);
    EXPECT_EQ(bounds, (std::vector{Mathematics::Rect{50, 90, 70, 30}}));
}
}
