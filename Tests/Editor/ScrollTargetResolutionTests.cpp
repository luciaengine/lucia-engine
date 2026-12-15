// set_scroll's target resolution over plain element trees.
//
// The walk takes the element itself when it is a ScrollView, else the first
// ScrollView at or below it. Docked panel content hangs off a Mount target
// owned by the docking model, never off the mount node's children, so the
// walk follows mount targets; a target without a ScrollView resolves to
// nothing rather than to a sibling subtree.
#include <gtest/gtest.h>

#include "DebugServer/ScrollTargetResolution.h"

#include "UI/Controls/Mount.h"
#include "UI/Controls/ScrollView.h"

#include <memory>

using GameEngine::Mount;
using GameEngine::ResolveScrollTarget;
using GameEngine::ScrollView;
using GameEngine::UIElement;

namespace
{
// A panel element holding one ScrollView, the shape a docked page has.
std::unique_ptr<UIElement> MakePanelWithScrollView(ScrollView** outScroll)
{
    auto panel = std::make_unique<UIElement>();
    auto scroll = std::make_unique<ScrollView>();
    ScrollView* scrollPtr = scroll.get();
    panel->AddChild(std::move(scroll));
    *outScroll = scrollPtr;
    return panel;
}
} // namespace

// A ScrollView element resolves to itself.
TEST(ScrollTargetResolution, AScrollViewElementResolvesToItself)
{
    ScrollView scroll;
    EXPECT_EQ(ResolveScrollTarget(&scroll), &scroll);
}

// An element above a ScrollView resolves to the first ScrollView below it.
TEST(ScrollTargetResolution, APanelResolvesToTheScrollViewItHolds)
{
    ScrollView* scroll = nullptr;
    std::unique_ptr<UIElement> panel = MakePanelWithScrollView(&scroll);
    EXPECT_EQ(ResolveScrollTarget(panel.get()), scroll);
}

// A docked panel's content hangs off the mount target, so a mount resolves
// through its target to the ScrollView inside.
TEST(ScrollTargetResolution, AMountResolvesThroughItsTarget)
{
    ScrollView* scroll = nullptr;
    std::unique_ptr<UIElement> panel = MakePanelWithScrollView(&scroll);
    auto mount = std::make_unique<Mount>();
    mount->SetTarget(panel.get());
    EXPECT_EQ(ResolveScrollTarget(mount.get()), scroll);
}

// A mount whose target holds no ScrollView resolves to nothing; the walk does
// not escape into another subtree of the mount node.
TEST(ScrollTargetResolution, AMountWhoseTargetHoldsNoScrollViewResolvesToNothing)
{
    auto mount = std::make_unique<Mount>();
    auto plain = std::make_unique<UIElement>();
    mount->SetTarget(plain.get());
    EXPECT_EQ(ResolveScrollTarget(mount.get()), nullptr);
}

// An element with no ScrollView at or below it resolves to nothing.
TEST(ScrollTargetResolution, AnElementWithoutAnyScrollViewResolvesToNothing)
{
    auto panel = std::make_unique<UIElement>();
    auto child = std::make_unique<UIElement>();
    panel->AddChild(std::move(child));
    EXPECT_EQ(ResolveScrollTarget(panel.get()), nullptr);
}

// A ScrollView placed under a mount node itself still resolves; the walk
// keeps the children of a mount node after its target.
TEST(ScrollTargetResolution, AScrollViewUnderAMountNodeResolvesToIt)
{
    auto mount = std::make_unique<Mount>();
    auto scroll = std::make_unique<ScrollView>();
    ScrollView* scrollPtr = scroll.get();
    mount->AddChild(std::move(scroll));
    EXPECT_EQ(ResolveScrollTarget(mount.get()), scrollPtr);
}

TEST(ScrollTargetResolution, AnElementInsideAScrollViewResolvesToItsEnclosingScrollView)
{
    auto root = std::make_unique<UIElement>();
    auto scroll = std::make_unique<ScrollView>();
    ScrollView* scrollPtr = scroll.get();
    auto content = std::make_unique<UIElement>();
    auto row = std::make_unique<UIElement>();
    UIElement* rowPtr = row.get();
    content->AddChild(std::move(row));
    scroll->AddChild(std::move(content));
    auto sibling = std::make_unique<UIElement>();
    UIElement* siblingPtr = sibling.get();
    root->AddChild(std::move(scroll));
    root->AddChild(std::move(sibling));

    EXPECT_EQ(ResolveScrollTarget(rowPtr), scrollPtr);
    EXPECT_EQ(ResolveScrollTarget(siblingPtr), nullptr);
}
