#include <gtest/gtest.h>

#include "Input/KeyCodes.h"
#include "UI/Controls/DockLeaf.h"
#include "UI/Controls/DockTab.h"
#include "UI/Controls/DockTabBar.h"
#include "UI/Controls/DockspaceElement.h"
#include "UI/Controls/Mount.h"
#include "UI/Internal/LayoutAccess.h"
#include "UI/Layout/Docking.h"
#include "UI/Registration/ElementRegistration.h"
#include "UI/StyleProperties.h"
#include "UI/UIEvents.h"

#include <functional>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

using namespace GameEngine;

namespace
{

constexpr float kTabHeight = 24.0f;
constexpr float kTabWidth = 80.0f;
constexpr float kTabBX = 84.0f;

// Sends a press to the target and the release to the element the press captured,
// the way UIManager routes a captured pointer.
void Click(UIElement& target, int button, float downX, float downY, float upX, float upY)
{
    UIEvent down{};
    down.Id = kEventMouseDown;
    down.Button = button;
    down.X = downX;
    down.Y = downY;
    down.Target = &target;
    down.CurrentTarget = &target;
    target.DispatchEvent(down);

    UIElement* receiver = down.CaptureRequested ? down.CaptureRequested : &target;
    UIEvent up{};
    up.Id = kEventMouseUp;
    up.Button = button;
    up.X = upX;
    up.Y = upY;
    up.Target = receiver;
    up.CurrentTarget = receiver;
    receiver->DispatchEvent(up);
}

// Two tabs, A and B, in one leaf with a laid-out tab strip that does not overflow.
class DockTabCloseTests : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        UIRegistration::RegisterBuiltInControls();
        m_Model.RegisterPanel("A", &m_PanelA);
        m_Model.RegisterPanel("B", &m_PanelB);
        auto leaf = DockNode::MakeLeaf();
        leaf->AddTab("A");
        leaf->AddTab("B");
        m_Model.SetRoot(std::move(leaf));
        m_Dock.BindModel(&m_Model);
        m_Dock.RebuildFromModel();

        m_TabA = dynamic_cast<DockTab*>(m_Dock.FindById("tab:A"_sid));
        m_TabB = dynamic_cast<DockTab*>(m_Dock.FindById("tab:B"_sid));
        ASSERT_NE(m_TabA, nullptr);
        ASSERT_NE(m_TabB, nullptr);
        ASSERT_NE(dynamic_cast<DockTabBar*>(m_TabB->GetParent()), nullptr);
        UILayoutAccess::SetLastLayoutRect(*m_TabB->GetParent(), 0.0f, 0.0f, 400.0f, kTabHeight);
        UILayoutAccess::SetLastLayoutRect(*m_TabA, 0.0f, 0.0f, kTabWidth, kTabHeight);
        UILayoutAccess::SetLastLayoutRect(*m_TabB, kTabBX, 0.0f, kTabWidth, kTabHeight);
    }

    size_t TabCount() const { return m_Model.GetRoot()->GetTabs().size(); }

    UIElement m_PanelA{"panel-a"};
    UIElement m_PanelB{"panel-b"};
    DockingManager m_Model;
    DockspaceElement m_Dock;
    DockTab* m_TabA = nullptr;
    DockTab* m_TabB = nullptr;
};

} // namespace

TEST_F(DockTabCloseTests, MiddleClickClosesTheTabThroughTheHostCloseHandler)
{
    std::vector<std::string> closed;
    m_Dock.SetOnTabCloseRequested([&closed](const std::string& panelId) { closed.push_back(panelId); });

    const float x = kTabBX + kTabWidth * 0.5f;
    Click(*m_TabB, Input::kMouseButton_Middle, x, 12.0f, x + 2.0f, 13.0f);

    ASSERT_EQ(closed.size(), 1u);
    EXPECT_EQ(closed[0], "B");
}

TEST_F(DockTabCloseTests, DoubleClickRestoresTheSplitWhenTheTabIsRebuiltBetweenClicks)
{
    auto root = DockNode::MakeSplit(DockPosition::Left, 0.37f);
    root->First()->AddTab("A");
    root->Second()->AddTab("B");
    m_Model.SetRoot(std::move(root));
    ASSERT_TRUE(m_Dock.ToggleMaximizeLeaf("A"));
    ASSERT_FALSE(m_Dock.GetLayoutForPersistence()->IsLeaf());
    EXPECT_FLOAT_EQ(m_Dock.GetLayoutForPersistence()->GetSplitRatio(), 0.37f);

    for (int click = 0; click < 2; ++click)
    {
        m_Dock.RebuildFromModel();
        auto* tab = dynamic_cast<DockTab*>(m_Dock.FindById("tab:A"_sid));
        ASSERT_NE(tab, nullptr);
        UILayoutAccess::SetLastLayoutRect(*tab, 0.0f, 0.0f, kTabWidth, kTabHeight);
        Click(*tab, Input::kMouseButton_Left, 40.0f, 12.0f, 40.0f, 12.0f);
    }

    EXPECT_FALSE(m_Dock.IsMaximized());
    ASSERT_FALSE(m_Model.GetRoot()->IsLeaf());
    EXPECT_FLOAT_EQ(m_Model.GetRoot()->GetSplitRatio(), 0.37f);
    EXPECT_EQ(m_Model.GetRoot()->First()->GetTabs(), std::vector<std::string>{"A"});
    EXPECT_EQ(m_Model.GetRoot()->Second()->GetTabs(), std::vector<std::string>{"B"});
}

TEST_F(DockTabCloseTests, MiddleClickWithoutAHostHandlerRemovesTheTab)
{
    const float x = kTabBX + kTabWidth * 0.5f;
    Click(*m_TabB, Input::kMouseButton_Middle, x, 12.0f, x, 12.0f);

    ASSERT_EQ(TabCount(), 1u);
    EXPECT_EQ(m_Model.GetRoot()->GetTabs()[0], "A");
    EXPECT_EQ(m_Dock.FindById("tab:B"_sid), nullptr);
}

TEST_F(DockTabCloseTests, MiddleDragDoesNotClose)
{
    int closeRequests = 0;
    m_Dock.SetOnTabCloseRequested([&closeRequests](const std::string&) { ++closeRequests; });

    const float x = kTabBX + kTabWidth * 0.5f;
    Click(*m_TabB, Input::kMouseButton_Middle, x, 12.0f, x + 20.0f, 12.0f);

    EXPECT_EQ(closeRequests, 0);
    EXPECT_EQ(TabCount(), 2u);
}

TEST_F(DockTabCloseTests, MiddleReleaseOverAnotherTabDoesNotClose)
{
    int closeRequests = 0;
    m_Dock.SetOnTabCloseRequested([&closeRequests](const std::string&) { ++closeRequests; });

    // The press is on B's left edge and the release on A's right edge, 4 px away: a click distance.
    Click(*m_TabB, Input::kMouseButton_Middle, kTabBX, 12.0f, kTabWidth, 12.0f);

    EXPECT_EQ(closeRequests, 0);
    EXPECT_EQ(TabCount(), 2u);
}

TEST_F(DockTabCloseTests, RightClickOpensTheContextMenuAndDoesNotClose)
{
    std::vector<std::string> menus;
    int closeRequests = 0;
    m_Dock.SetOnTabContextMenu([&menus](const std::string& panelId, float, float) { menus.push_back(panelId); });
    m_Dock.SetOnTabCloseRequested([&closeRequests](const std::string&) { ++closeRequests; });

    const float x = kTabBX + kTabWidth * 0.5f;
    Click(*m_TabB, Input::kMouseButton_Right, x, 12.0f, x, 12.0f);

    ASSERT_EQ(menus.size(), 1u);
    EXPECT_EQ(menus[0], "B");
    EXPECT_EQ(closeRequests, 0);
    EXPECT_EQ(TabCount(), 2u);
}

TEST(DockTabCloseOutsideDockspaceTests, MiddleClickOnATabWithNoDockspaceDoesNothing)
{
    UIRegistration::RegisterBuiltInControls();
    DockTabBar bar;
    auto tabOwner = std::make_unique<DockTab>();
    DockTab* tab = tabOwner.get();
    tab->SetId("tab:Lonely");
    tab->AddClass("tab");
    bar.AddTabChild(std::move(tabOwner));
    UILayoutAccess::SetLastLayoutRect(bar, 0.0f, 0.0f, 400.0f, kTabHeight);
    UILayoutAccess::SetLastLayoutRect(*tab, 0.0f, 0.0f, kTabWidth, kTabHeight);

    Click(*tab, Input::kMouseButton_Middle, 10.0f, 12.0f, 10.0f, 12.0f);

    EXPECT_EQ(bar.FindById("tab:Lonely"_sid), tab);
}

TEST_F(DockTabCloseTests, MiddleDragThatComesBackToThePressDoesNotClose)
{
    int closeRequests = 0;
    m_Dock.SetOnTabCloseRequested([&closeRequests](const std::string&) { ++closeRequests; });
    UIElement* bar = m_TabB->GetParent();

    const float x = kTabBX + kTabWidth * 0.5f;
    UIEvent down{};
    down.Id = kEventMouseDown;
    down.Button = Input::kMouseButton_Middle;
    down.X = x;
    down.Y = 12.0f;
    m_TabB->DispatchEvent(down);
    ASSERT_EQ(down.CaptureRequested, bar);

    UIEvent move{};
    move.Id = kEventMouseMove;
    move.X = x + 30.0f;
    move.Y = 12.0f;
    bar->DispatchEvent(move);

    UIEvent up{};
    up.Id = kEventMouseUp;
    up.Button = Input::kMouseButton_Middle;
    up.X = x;
    up.Y = 12.0f;
    bar->DispatchEvent(up);

    EXPECT_EQ(closeRequests, 0);
}

TEST_F(DockTabCloseTests, MiddleClickOnAScrollArrowDoesNotCloseTheTabUnderIt)
{
    int closeRequests = 0;
    m_Dock.SetOnTabCloseRequested([&closeRequests](const std::string&) { ++closeRequests; });
    UIElement* bar = m_TabB->GetParent();
    UILayoutAccess::SetLastLayoutRect(*bar, 0.0f, 0.0f, 120.0f, kTabHeight);
    UIElement* arrow = nullptr;
    for (const auto& child : bar->GetChildren())
    {
        if (child && child->HasClass("dock-tab-scroll-right"))
            arrow = child.get();
    }
    ASSERT_NE(arrow, nullptr);
    arrow->RemoveClass("hidden");
    UILayoutAccess::SetLastLayoutRect(*arrow, 100.0f, 0.0f, 20.0f, kTabHeight);

    // The arrow lies over the end of tab B. Its press bubbles to the tab bar.
    Click(*bar, Input::kMouseButton_Middle, 110.0f, 12.0f, 110.0f, 12.0f);

    EXPECT_EQ(closeRequests, 0);
    EXPECT_EQ(TabCount(), 2u);
}

TEST_F(DockTabCloseTests, CancelledMiddlePressClosesNothingOnALaterRelease)
{
    int closeRequests = 0;
    m_Dock.SetOnTabCloseRequested([&closeRequests](const std::string&) { ++closeRequests; });
    UIElement* bar = m_TabB->GetParent();

    const float x = kTabBX + kTabWidth * 0.5f;
    UIEvent down{};
    down.Id = kEventMouseDown;
    down.Button = Input::kMouseButton_Middle;
    down.X = x;
    down.Y = 12.0f;
    m_TabB->DispatchEvent(down);
    ASSERT_EQ(down.CaptureRequested, bar);

    UIEvent cancel{};
    cancel.Id = kEventMouseCancel;
    cancel.Button = Input::kMouseButton_Middle;
    bar->DispatchEvent(cancel);

    UIEvent up{};
    up.Id = kEventMouseUp;
    up.Button = Input::kMouseButton_Middle;
    up.X = x;
    up.Y = 12.0f;
    bar->DispatchEvent(up);

    EXPECT_EQ(closeRequests, 0);
    EXPECT_EQ(TabCount(), 2u);
}

TEST_F(DockTabCloseTests, CancelledMiddlePressStopsPanningAnOverflowingStrip)
{
    UIElement* bar = m_TabB->GetParent();
    UILayoutAccess::SetLastLayoutRect(*bar, 0.0f, 0.0f, 120.0f, kTabHeight);
    ASSERT_FALSE(m_TabA->Style().Get(Style::PositionLeft).has_value());

    UIEvent down{};
    down.Id = kEventMouseDown;
    down.Button = Input::kMouseButton_Middle;
    down.X = 40.0f;
    down.Y = 12.0f;
    m_TabA->DispatchEvent(down);
    ASSERT_EQ(down.CaptureRequested, bar);
    ASSERT_TRUE(bar->HasClass("middle-panning"));

    UIEvent cancel{};
    cancel.Id = kEventMouseCancel;
    cancel.Button = Input::kMouseButton_Middle;
    bar->DispatchEvent(cancel);
    EXPECT_FALSE(bar->HasClass("middle-panning"));

    // Without the press, a move over the strip does not scroll it.
    UIEvent move{};
    move.Id = kEventMouseMove;
    move.X = 10.0f;
    move.Y = 12.0f;
    bar->DispatchEvent(move);

    EXPECT_FALSE(m_TabA->Style().Get(Style::PositionLeft).has_value());
}

namespace
{

class DispatchDepthGuard
{
  public:
    DispatchDepthGuard() { UIElement::SetInEventDispatch(true); }
    ~DispatchDepthGuard() { UIElement::SetInEventDispatch(false); }
};

struct EditorLikeDockFixture
{
    DockingManager model;
    DockspaceElement dock;
    std::vector<std::unique_ptr<UIElement>> panels;

    UIElement* AddPanel(const std::string& id)
    {
        auto panel = std::make_unique<UIElement>(id);
        UIElement* raw = panel.get();
        model.RegisterPanel(id, raw);
        panels.push_back(std::move(panel));
        return raw;
    }

    // Mirrors Apps/Editor/Assets/UI/layout.uxml so sibling subtree promotion
    // reuses leaf paths ("01" and "1") when bottom or right leaves collapse.
    void BuildDefaultLayout()
    {
        UIRegistration::RegisterBuiltInControls();
        for (const char* id : {"Hierarchy", "SceneView", "GameView", "Settings", "Assets", "Log", "ScriptErrors",
                               "ShaderErrors", "Monitors", "AssetView", "Inspector", "Build"})
        {
            AddPanel(id);
        }

        auto root = DockNode::MakeSplit(DockPosition::Left, 0.80f);
        root->First()->SetSplit(DockPosition::Top, 0.75f, DockNode::MakeLeaf(), DockNode::MakeLeaf());
        root->First()->First()->SetSplit(DockPosition::Left, 0.25f, DockNode::MakeLeaf(), DockNode::MakeLeaf());
        root->First()->First()->First()->AddTab("Hierarchy");
        auto* sceneLeaf = root->First()->First()->Second();
        sceneLeaf->AddTab("SceneView");
        sceneLeaf->AddTab("GameView");
        sceneLeaf->AddTab("Settings");

        root->First()->Second()->SetSplit(DockPosition::Left, 0.705f, DockNode::MakeLeaf(), DockNode::MakeLeaf());
        auto* assetsLeaf = root->First()->Second()->First();
        assetsLeaf->AddTab("Assets");
        assetsLeaf->AddTab("Log");
        assetsLeaf->AddTab("ScriptErrors");
        assetsLeaf->AddTab("ShaderErrors");
        assetsLeaf->AddTab("Monitors");
        root->First()->Second()->Second()->AddTab("AssetView");

        root->Second()->AddTab("Inspector");
        root->Second()->AddTab("Build");

        model.SetRoot(std::move(root));
        dock.BindModel(&model);
        dock.RebuildFromModel();
    }
};

void AssertAllLeavesConsistent(DockspaceElement& dock, const DockingManager& model)
{
    std::unordered_set<UIElement*> seenTargets;
    std::function<void(UIElement*)> walk = [&walk, &model, &seenTargets](UIElement* el)
    {
        if (!el)
            return;
        if (auto* leaf = dynamic_cast<DockLeaf*>(el))
        {
            const std::string leafId = leaf->GetId();
            ASSERT_EQ(leafId.rfind("leaf:", 0), 0u) << leafId;
            const std::string path = leafId.substr(5);
            const DockNode* modelLeaf = model.FindNodeByPath(path);
            ASSERT_NE(modelLeaf, nullptr) << "UI leaf missing from model: " << leafId;
            ASSERT_TRUE(modelLeaf->IsLeaf()) << "UI leaf path is a split in model: " << leafId;

            std::vector<std::string> expectedRegistered;
            for (const std::string& id : modelLeaf->GetTabs())
            {
                if (model.GetPanel(id))
                    expectedRegistered.push_back(id);
            }
            ASSERT_FALSE(expectedRegistered.empty()) << "empty leaf should have collapsed: " << leafId;
            const std::string& modelActive = modelLeaf->GetActivePanelId();
            const std::string expectedActive =
                std::find(expectedRegistered.begin(), expectedRegistered.end(), modelActive) != expectedRegistered.end()
                    ? modelActive
                    : expectedRegistered.front();

            UIElement* tabBar = nullptr;
            UIElement* content = nullptr;
            for (const auto& child : leaf->GetChildren())
            {
                if (child->HasClass("tabbar"))
                    tabBar = child.get();
                if (child->HasClass("dock-content"))
                    content = child.get();
            }
            ASSERT_NE(tabBar, nullptr) << "missing tabbar on " << leafId;
            ASSERT_NE(content, nullptr) << "missing dock-content on " << leafId;

            std::vector<std::string> uiTabs;
            std::string activeTabId;
            for (const auto& tabChild : tabBar->GetChildren())
            {
                if (!tabChild->HasClass("tab"))
                    continue;
                const std::string id = tabChild->GetId();
                ASSERT_EQ(id.rfind("tab:", 0), 0u);
                uiTabs.push_back(id.substr(4));
                if (tabChild->HasClass("active"))
                    activeTabId = id.substr(4);
            }
            EXPECT_EQ(uiTabs, expectedRegistered) << "tab list mismatch on " << leafId;
            EXPECT_EQ(activeTabId, expectedActive) << "active tab mismatch on " << leafId;

            std::vector<std::string> panelClasses;
            for (const std::string& cls : content->GetClasses())
            {
                if (cls.rfind("dock-content-", 0) == 0)
                    panelClasses.push_back(cls);
            }
            EXPECT_EQ(panelClasses, std::vector<std::string>{"dock-content-" + expectedActive})
                << "dock-content-<panelId> class mismatch on " << leafId;

            Mount* mount = nullptr;
            for (const auto& contentChild : content->GetChildren())
            {
                if (auto* candidateMount = dynamic_cast<Mount*>(contentChild.get()))
                {
                    mount = candidateMount;
                    break;
                }
            }
            ASSERT_NE(mount, nullptr) << "missing mount on " << leafId;
            EXPECT_EQ(mount->GetId(), "mount:" + expectedActive) << "mount id mismatch on " << leafId;
            UIElement* expectedTarget = model.GetPanel(expectedActive);
            EXPECT_EQ(mount->GetTarget(), expectedTarget) << "mount target mismatch on " << leafId;
            if (expectedTarget)
                EXPECT_TRUE(seenTargets.insert(expectedTarget).second)
                    << "panel mounted in multiple leaves: " << expectedActive;
            return;
        }
        for (const auto& child : el->GetChildren())
            walk(child.get());
    };
    walk(&dock);
}

void ClosePanelExpectingRebuildOnFallback(EditorLikeDockFixture& f, const std::string& panelId)
{
    if (!f.dock.RequestTabRemoval(panelId))
        f.dock.RebuildFromModel();
}

} // namespace

TEST(DockTabCloseRegressionTests, ClosingLastTabWhenSiblingSubtreeReusesLeafPathFallsBackAndPreservesSiblingMount)
{
    // Sequence A: collapse "010" (Assets..Monitors), then close AssetView at "01"
    // so "001" [SceneView, GameView, Settings] shifts onto path "01".
    {
        EditorLikeDockFixture f;
        f.BuildDefaultLayout();
        for (const char* id : {"Log", "ScriptErrors", "ShaderErrors", "Monitors", "Assets"})
            ClosePanelExpectingRebuildOnFallback(f, id);

        const auto before = f.dock.GetInstrumentation();
        const bool patched = f.dock.RequestTabRemoval("AssetView");
        EXPECT_FALSE(patched);
        EXPECT_EQ(f.dock.GetInstrumentation().patchFallbacks, before.patchFallbacks + 1u);
        EXPECT_EQ(f.dock.GetInstrumentation().lastFallbackReason, DockPatchFallbackReason::SourceLeafCollapsed);
        f.dock.RebuildFromModel();
        AssertAllLeavesConsistent(f.dock, f.model);
    }

    // Sequence B: collapse "011" (AssetView), close Log..Monitors, then close Assets at "01"
    // so "001" [SceneView, GameView, Settings] shifts onto path "01".
    {
        EditorLikeDockFixture f;
        f.BuildDefaultLayout();
        for (const char* id : {"AssetView", "Log", "ScriptErrors", "ShaderErrors", "Monitors"})
            ClosePanelExpectingRebuildOnFallback(f, id);

        const auto before = f.dock.GetInstrumentation();
        const bool patched = f.dock.RequestTabRemoval("Assets");
        EXPECT_FALSE(patched);
        EXPECT_EQ(f.dock.GetInstrumentation().patchFallbacks, before.patchFallbacks + 1u);
        EXPECT_EQ(f.dock.GetInstrumentation().lastFallbackReason, DockPatchFallbackReason::SourceLeafCollapsed);
        f.dock.RebuildFromModel();
        AssertAllLeavesConsistent(f.dock, f.model);
    }

    // Sequence C: collapse "011" (AssetView) and close Build, then close Inspector at "1"
    // so "01" [Assets..Monitors] shifts onto path "1".
    {
        EditorLikeDockFixture f;
        f.BuildDefaultLayout();
        ClosePanelExpectingRebuildOnFallback(f, "AssetView");
        ClosePanelExpectingRebuildOnFallback(f, "Build");

        const auto before = f.dock.GetInstrumentation();
        const bool patched = f.dock.RequestTabRemoval("Inspector");
        EXPECT_FALSE(patched);
        EXPECT_EQ(f.dock.GetInstrumentation().patchFallbacks, before.patchFallbacks + 1u);
        EXPECT_EQ(f.dock.GetInstrumentation().lastFallbackReason, DockPatchFallbackReason::SourceLeafCollapsed);
        f.dock.RebuildFromModel();
        AssertAllLeavesConsistent(f.dock, f.model);
    }
}

TEST(DockTabCloseRegressionTests, ClosingAllSiblingTabsNextToAssetsKeepsAssetsMountedWithContent)
{
    // (a) Assets stays active while all sibling tabs close.
    {
        EditorLikeDockFixture f;
        f.BuildDefaultLayout();
        for (const char* id : {"Log", "ScriptErrors", "ShaderErrors", "Monitors"})
        {
            EXPECT_TRUE(f.dock.RequestTabRemoval(id));
            AssertAllLeavesConsistent(f.dock, f.model);
        }
    }

    // (b) Activate Log, then close Log..Monitors returning to Assets; dock-content class must return to Assets.
    {
        EditorLikeDockFixture f;
        f.BuildDefaultLayout();
        ASSERT_TRUE(f.dock.RequestActivationPatch("Log"));
        AssertAllLeavesConsistent(f.dock, f.model);
        for (const char* id : {"Log", "ScriptErrors", "ShaderErrors", "Monitors"})
        {
            EXPECT_TRUE(f.dock.RequestTabRemoval(id));
            AssertAllLeavesConsistent(f.dock, f.model);
        }
    }

    // (c) Close AssetView first (collapsing "011" so bottom becomes "01"), then close Log..Monitors.
    {
        EditorLikeDockFixture f;
        f.BuildDefaultLayout();
        ClosePanelExpectingRebuildOnFallback(f, "AssetView");
        AssertAllLeavesConsistent(f.dock, f.model);
        for (const char* id : {"Log", "ScriptErrors", "ShaderErrors", "Monitors"})
        {
            EXPECT_TRUE(f.dock.RequestTabRemoval(id));
            AssertAllLeavesConsistent(f.dock, f.model);
        }
    }
}

TEST(DockTabCloseRegressionTests, ClosingOnlyVisibleTabWithUnregisteredSiblingFallsBackToRebuild)
{
    UIRegistration::RegisterBuiltInControls();
    DockingManager model;
    UIElement assets("Assets");
    model.RegisterPanel("Assets", &assets);
    auto leaf = DockNode::MakeLeaf();
    leaf->AddTab("Assets");
    leaf->AddTab("UnregisteredPanel");
    model.SetRoot(std::move(leaf));

    DockspaceElement dock;
    dock.BindModel(&model);
    dock.RebuildFromModel();

    const bool patched = dock.RequestTabRemoval("Assets");
    EXPECT_FALSE(patched);
    EXPECT_EQ(dock.GetInstrumentation().lastFallbackReason, DockPatchFallbackReason::SourceLeafCollapsed);
    dock.RebuildFromModel();
    EXPECT_EQ(dock.FindById("tab:Assets"_sid), nullptr);
    EXPECT_EQ(model.GetRoot()->GetTabs(), std::vector<std::string>{"UnregisteredPanel"});
}

TEST(DockTabCloseRegressionTests, ClosingTabWhileRebuildPendingMutatesModelWithoutPatchingStaleUI)
{
    UIRegistration::RegisterBuiltInControls();
    DockingManager model;
    UIElement a("A"), b("B"), c("C");
    model.RegisterPanel("A", &a);
    model.RegisterPanel("B", &b);
    model.RegisterPanel("C", &c);
    auto leaf = DockNode::MakeLeaf();
    leaf->AddTab("A");
    leaf->AddTab("B");
    leaf->AddTab("C");
    model.SetRoot(std::move(leaf));

    DockspaceElement dock;
    dock.BindModel(&model);
    dock.RebuildFromModel();
    dock.RequestRebuildFromModel();

    const bool patched = dock.RequestTabRemoval("C");
    EXPECT_FALSE(patched);
    EXPECT_EQ(dock.GetInstrumentation().lastFallbackReason, DockPatchFallbackReason::TargetPathInvalidated);
    EXPECT_EQ(model.GetRoot()->GetTabs(), (std::vector<std::string>{"A", "B"}));
    EXPECT_NE(dock.FindById("tab:C"_sid), nullptr);

    dock.RebuildFromModel();
    AssertAllLeavesConsistent(dock, model);
}

TEST(DockTabCloseRegressionTests, ClosingSecondTabWhileFirstRemovalDeferredInEventDispatchFallsBackCleanly)
{
    UIRegistration::RegisterBuiltInControls();
    DockingManager model;
    UIElement a("A"), b("B"), c("C");
    model.RegisterPanel("A", &a);
    model.RegisterPanel("B", &b);
    model.RegisterPanel("C", &c);
    auto leaf = DockNode::MakeLeaf();
    leaf->AddTab("A");
    leaf->AddTab("B");
    leaf->AddTab("C");
    model.SetRoot(std::move(leaf));

    DockspaceElement dock;
    dock.BindModel(&model);
    dock.RebuildFromModel();

    {
        DispatchDepthGuard guard;
        EXPECT_TRUE(dock.RequestTabRemoval("C"));
        const bool secondPatched = dock.RequestTabRemoval("B");
        EXPECT_FALSE(secondPatched);
        EXPECT_EQ(dock.GetInstrumentation().lastFallbackReason, DockPatchFallbackReason::TabVectorMismatch);
    }

    dock.RebuildFromModel();
    AssertAllLeavesConsistent(dock, model);
}
