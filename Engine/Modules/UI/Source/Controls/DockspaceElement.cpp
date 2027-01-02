#include "UI/Controls/DockspaceElement.h"
#include "UI/Internal/LayoutAccess.h"
#include "UI/Controls/WeightedPane.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Mount.h"
#include "UI/Controls/SplitView.h"
#include "UI/Controls/Splitter.h"
#include "UI/Controls/DockLeaf.h"
#include "UI/Controls/DockTabBar.h"
#include "UI/Controls/DockTab.h"
#include "UI/Controls/DockPanel.h"
#include "UI/UIStyle.h"
#include "UI/UIManager.h"
#include "UI/StyleProperties.h"
#include "Platform/SystemMetrics.h"

#include "UI/Controls/DockOverlay.h"

#include <algorithm>
#include <cmath>

using namespace GameEngine;
using namespace GameEngine::Rendering::Geometry;

namespace
{
bool IsFloatingDockspace(const DockspaceElement* dockspace)
{
    const UIElement* cur = dockspace;
    int depth = 0;
    constexpr int kMaxDepth = 64;
    while (cur && depth++ < kMaxDepth)
    {
        if (cur->HasClass("floating"))
            return true;
        cur = cur->GetParent();
    }
    return false;
}

void UpdateDockContentPanelClass(UIElement* content, const std::string& activePanelId)
{
    if (!content)
        return;

    // Keep "dock-content" and replace only panel-specific "dock-content-<id>" classes.
    const std::vector<std::string> classes = content->GetClasses();
    for (const std::string& cls : classes)
    {
        if (cls.starts_with("dock-content-"))
            content->RemoveClass(cls);
    }
    if (!activePanelId.empty())
        content->AddClass("dock-content-" + activePanelId);
}

std::vector<std::string> CollectRegisteredLeafTabs(const DockingManager& model, const DockNode& leaf)
{
    std::vector<std::string> registered;
    for (const std::string& id : leaf.GetTabs())
    {
        if (model.GetPanel(id))
            registered.push_back(id);
    }
    return registered;
}

std::string ResolveShownTabId(const DockNode& leaf, const std::vector<std::string>& registeredTabs)
{
    if (registeredTabs.empty())
        return {};
    const std::string& activePanelId = leaf.GetActivePanelId();
    if (std::ranges::find(registeredTabs, activePanelId) != registeredTabs.end())
        return activePanelId;
    return registeredTabs.front();
}
} // namespace

// ---------------------------------------------------------------------------
// Shared helpers
// ---------------------------------------------------------------------------

void DockspaceElement::Fallback(DockPatchFallbackReason reason)
{
    ++m_Instrumentation.patchFallbacks;
    m_Instrumentation.lastFallbackReason = reason;
    RequestRebuildFromModel();
}

DockspaceElement::LeafView DockspaceElement::ResolveLeafByPanelId(const std::string& panelId)
{
    LeafView view{};

    std::function<void(UIElement*)> search = [&](UIElement* el)
    {
        if (!el || view.leaf)
            return;
        if (auto* leaf = dynamic_cast<DockLeaf*>(el))
        {
            UIElement* leafTabBar = nullptr;
            UIElement* leafContent = nullptr;
            bool matched = false;
            const std::string targetTabId = std::string("tab:") + panelId;
            for (auto& child : leaf->GetChildren())
            {
                if (child->HasClass("tabbar"))
                {
                    for (auto& tabChild : child->GetChildren())
                    {
                        if (tabChild->GetId() == targetTabId)
                        {
                            leafTabBar = child.get();
                            matched = true;
                            break;
                        }
                    }
                }
                if (child->HasClass("dock-content"))
                    leafContent = child.get();
            }
            if (matched)
            {
                view.leaf = leaf;
                view.tabBar = leafTabBar;
                view.content = leafContent;
                const std::string leafId = leaf->GetId();
                const std::string prefix = "leaf:";
                if (leafId.starts_with(prefix))
                    view.leafPath = leafId.substr(prefix.size());
                if (view.content)
                {
                    for (auto& contentChild : view.content->GetChildren())
                    {
                        if (auto* mount = dynamic_cast<Mount*>(contentChild.get()))
                        {
                            view.mount = mount;
                            break;
                        }
                    }
                }
            }
            return;
        }
        for (auto& child : el->GetChildren())
            search(child.get());
    };
    search(this);
    return view;
}

DockspaceElement::LeafView DockspaceElement::ResolveLeafByPath(const std::string& leafPath)
{
    LeafView view{};
    const std::string leafId = "leaf:" + leafPath;

    std::function<void(UIElement*)> search = [&](UIElement* el)
    {
        if (!el || view.leaf)
            return;
        if (auto* leaf = dynamic_cast<DockLeaf*>(el))
        {
            if (leaf->GetId() == leafId)
            {
                view.leaf = leaf;
                view.leafPath = leafPath;
                for (auto& child : leaf->GetChildren())
                {
                    if (child->HasClass("tabbar"))
                        view.tabBar = child.get();
                    if (child->HasClass("dock-content"))
                        view.content = child.get();
                }
                if (view.content)
                {
                    for (auto& contentChild : view.content->GetChildren())
                    {
                        if (auto* m = dynamic_cast<Mount*>(contentChild.get()))
                        {
                            view.mount = m;
                            break;
                        }
                    }
                }
            }
            return;
        }
        for (auto& child : el->GetChildren())
            search(child.get());
    };
    search(this);
    return view;
}

void DockspaceElement::ApplyActiveTabVisuals(const LeafView& view, const std::string& activePanelId)
{
    if (!view.tabBar || !view.content || !view.leaf || !m_Model)
        return;

    for (auto& tabChild : view.tabBar->GetChildren())
    {
        bool isActive = (tabChild->GetId() == std::string("tab:") + activePanelId);
        if (isActive && !tabChild->HasClass("active"))
            tabChild->AddClass("active");
        else if (!isActive && tabChild->HasClass("active"))
            tabChild->RemoveClass("active");
    }
    if (auto* tabBar = dynamic_cast<DockTabBar*>(view.tabBar))
        tabBar->EnsureTabVisible(activePanelId);

    view.content->RemoveClass("overflow-visible");
    view.leaf->RemoveClass("overflow-visible");
    UpdateDockContentPanelClass(view.content, activePanelId);
    UIElement* panel = m_Model->GetPanel(activePanelId);
    if (panel)
    {
        if (auto* dp = dynamic_cast<DockPanel*>(panel))
        {
            if (dp->WantsDockContentOverflowVisible())
            {
                view.content->AddClass("overflow-visible");
                view.leaf->AddClass("overflow-visible");
            }
        }
    }

    if (panel)
    {
        if (UIManager* owner = GetOwnerManager())
            panel->SetOwnerManager(owner);
        if (view.mount)
        {
            view.mount->SwapTargetForActivation(panel);
            view.mount->SetId(std::string("mount:") + activePanelId);
        }
        else
        {
            auto mount = std::make_unique<Mount>();
            mount->SetId(std::string("mount:") + activePanelId);
            mount->AddClass("mount");
            mount->SetTarget(panel);
            view.content->AddChild(std::move(mount));
        }
    }
}

// ---------------------------------------------------------------------------
// Patch methods
// ---------------------------------------------------------------------------

bool DockspaceElement::RequestActivationPatch(const std::string& panelId)
{
    if (!m_Model)
        return false;

    if (!m_Model->ActivateTab(panelId))
        return false;

    if (m_NeedsRebuild)
        return false;

    if (PatchActiveTabInLeaf(panelId))
    {
        ++m_Instrumentation.activationPatches;
        return true;
    }

    ++m_Instrumentation.patchFallbacks;
    RequestRebuildFromModel();
    return false;
}

bool DockspaceElement::PatchActiveTabInLeaf(const std::string& panelId)
{
    if (!m_Model || !m_Model->GetPanel(panelId))
        return false;

    LeafView view = ResolveLeafByPanelId(panelId);
    if (!view.leaf || !view.tabBar || !view.content)
        return false;

    ApplyActiveTabVisuals(view, panelId);
    return true;
}

static void ShiftTabSubtree(UIElement* el, float dx) {
    for (const auto& child : el->GetChildren()) {
        UIElement* c = child.get();
        UILayoutAccess::SetLastLayoutRect(*c, c->GetLayoutX() + dx, c->GetLayoutY(),
                             c->GetLayoutWidth(), c->GetLayoutHeight());
        ShiftTabSubtree(c, dx);
    }
}

bool DockspaceElement::RequestTabReorder(const std::string& leafPath)
{
    if (!m_Model)
        return false;
    if (m_NeedsRebuild)
    {
        Fallback(DockPatchFallbackReason::TargetPathInvalidated);
        return false;
    }

    LeafView view = ResolveLeafByPath(leafPath);
    if (!view.leaf || !view.tabBar)
    {
        Fallback(DockPatchFallbackReason::MissingUINodes);
        return false;
    }

    const DockNode* modelLeaf = m_Model->FindNodeByPath(leafPath);
    if (!modelLeaf || !modelLeaf->IsLeaf())
    {
        Fallback(DockPatchFallbackReason::TargetPathInvalidated);
        return false;
    }

    const auto& modelTabs = modelLeaf->GetTabs();
    auto& tabChildren = view.tabBar->GetMutableChildren();

    const size_t uiTabCount = static_cast<size_t>(std::count_if(
        tabChildren.begin(), tabChildren.end(), [](const auto& child) { return child && child->HasClass("tab"); }));
    if (uiTabCount != modelTabs.size())
    {
        Fallback(DockPatchFallbackReason::TabVectorMismatch);
        return false;
    }

    // Reorder existing DockTab children to match model order (move, don't recreate).
    for (size_t i = 0; i < modelTabs.size(); ++i)
    {
        const std::string expectedId = "tab:" + modelTabs[i];
        if (tabChildren[i]->GetId() == expectedId)
            continue;

        // Find the matching tab and swap it into position.
        bool found = false;
        for (size_t j = i + 1; j < modelTabs.size(); ++j)
        {
            if (tabChildren[j]->GetId() == expectedId)
            {
                // Swap layout X positions so hit testing is immediate (don't wait for Yoga)
                float xi = tabChildren[i]->GetLayoutX();
                float xj = tabChildren[j]->GetLayoutX();
                float wi = tabChildren[i]->GetLayoutWidth();
                float wj = tabChildren[j]->GetLayoutWidth();
                float yi = tabChildren[i]->GetLayoutY();
                float hi = tabChildren[i]->GetLayoutHeight();
                float yj = tabChildren[j]->GetLayoutY();
                float hj = tabChildren[j]->GetLayoutHeight();
                UILayoutAccess::SetLastLayoutRect(*tabChildren[i], xj, yi, wi, hi);
                UILayoutAccess::SetLastLayoutRect(*tabChildren[j], xi, yj, wj, hj);

                // Shift child subtrees so labels move with tabs
                ShiftTabSubtree(tabChildren[i].get(), xj - xi);
                ShiftTabSubtree(tabChildren[j].get(), xi - xj);

                std::swap(tabChildren[i], tabChildren[j]);
                found = true;
                break;
            }
        }
        if (!found)
        {
            Fallback(DockPatchFallbackReason::TabVectorMismatch);
            return false;
        }
    }

    // Reassign sequential X positions based on current widths to avoid gaps/overlaps
    {
        float curX = view.tabBar->GetLayoutX() + view.tabBar->GetLayoutPadding().Left;
        for (size_t i = 0; i < modelTabs.size(); ++i)
        {
            auto& child = tabChildren[i];
            float oldX = child->GetLayoutX();
            float w = child->GetLayoutWidth();
            float h = child->GetLayoutHeight();
            float y = child->GetLayoutY();
            UILayoutAccess::SetLastLayoutRect(*child, curX, y, w, h);
            float dx = curX - oldX;
            if (dx != 0.0f)
                ShiftTabSubtree(child.get(), dx);
            curX += w + 4.0f;
        }
    }

    view.tabBar->MarkDirty(ChildrenDirty | LayoutDirty);
    ++m_Instrumentation.reorderPatches;
    return true;
}

void DockspaceElement::RequestTabClose(const std::string& panelId)
{
    if (m_OnTabCloseRequested)
    {
        m_OnTabCloseRequested(panelId);
        return;
    }
    (void)RequestTabRemoval(panelId);
}

bool DockspaceElement::RequestTabRemoval(const std::string& panelId)
{
    if (!m_Model)
        return false;

    if (m_NeedsRebuild)
    {
        if (!m_Model->RemoveTab(panelId))
            return false;
        Fallback(DockPatchFallbackReason::TargetPathInvalidated);
        return false;
    }

    // Pre-mutation snapshot.
    LeafView view = ResolveLeafByPanelId(panelId);
    if (!view.leaf || !view.tabBar || !view.content)
    {
        Fallback(DockPatchFallbackReason::MissingUINodes);
        return false;
    }

    const std::string targetTabId = std::string("tab:") + panelId;
    size_t tabCountBefore = 0;
    bool wasActive = false;
    bool uiTabsValid = true;
    UIElement* tabToRemove = nullptr;
    std::vector<std::string> expectedRemainingUiTabs;
    for (auto& ch : view.tabBar->GetChildren())
    {
        if (!ch || !ch->HasClass("tab"))
            continue;
        ++tabCountBefore;
        const std::string& id = ch->GetId();
        if (id == targetTabId)
        {
            tabToRemove = ch.get();
            if (ch->HasClass("active"))
                wasActive = true;
            continue;
        }
        if (id.starts_with("tab:"))
            expectedRemainingUiTabs.push_back(id.substr(4));
        else
            uiTabsValid = false;
    }

    // Floating dockspaces with 2->1 tab transition need tabbar visibility change.
    const bool isFloating = IsFloatingDockspace(this);
    if (isFloating && tabCountBefore <= 2)
    {
        SyncSplitRatiosFromUI();
        if (!m_Model->RemoveTab(panelId))
            return false;
        Fallback(DockPatchFallbackReason::FloatingTabbarTransition);
        return false;
    }

    // Closing the last tab collapses the leaf; sibling subtree promotion can reuse
    // view.leafPath, so check collapse before mutating the model.
    const DockNode* preLeaf = m_Model->FindNodeByPath(view.leafPath);
    const bool preLeafMatches = preLeaf && preLeaf->IsLeaf() &&
        std::ranges::find(preLeaf->GetTabs(), panelId) != preLeaf->GetTabs().end();
    const bool sourceLeafWillCollapse =
        !preLeafMatches || preLeaf->GetTabs().size() <= 1 || tabCountBefore <= 1;
    if (sourceLeafWillCollapse)
    {
        SyncSplitRatiosFromUI();
        if (!m_Model->RemoveTab(panelId))
            return false;
        Fallback(DockPatchFallbackReason::SourceLeafCollapsed);
        return false;
    }

    // Mutate model.
    if (!m_Model->RemoveTab(panelId))
        return false;

    // Post-mutation: verify the leaf and remaining visible tab list still match.
    const DockNode* postLeaf = m_Model->FindNodeByPath(view.leafPath);
    if (!postLeaf || !postLeaf->IsLeaf() || postLeaf->GetTabs().empty())
    {
        Fallback(DockPatchFallbackReason::SourceLeafCollapsed);
        return false;
    }
    const std::vector<std::string> postRegisteredTabs = CollectRegisteredLeafTabs(*m_Model, *postLeaf);
    if (postRegisteredTabs.empty() || !uiTabsValid || postRegisteredTabs != expectedRemainingUiTabs)
    {
        Fallback(DockPatchFallbackReason::TabVectorMismatch);
        return false;
    }
    const std::string shownId = ResolveShownTabId(*postLeaf, postRegisteredTabs);
    UIElement* expectedActivePanel = m_Model->GetPanel(shownId);
    if (!expectedActivePanel || !view.mount)
    {
        Fallback(DockPatchFallbackReason::TabVectorMismatch);
        return false;
    }

    if (tabToRemove)
        view.tabBar->RemoveChild(tabToRemove);

    if (wasActive || view.mount->GetTarget() != expectedActivePanel)
        ApplyActiveTabVisuals(view, shownId);

    ++m_Instrumentation.tabRemovalPatches;
    return true;
}

bool DockspaceElement::RequestTabAddition(const std::string& leafPath, const std::string& panelId)
{
    if (!m_Model)
        return false;
    if (m_NeedsRebuild)
    {
        if (!m_Model->DockAsTabInLeafByPath(leafPath, panelId))
            return false;
        m_Model->ActivateTab(panelId);
        Fallback(DockPatchFallbackReason::TargetPathInvalidated);
        return false;
    }

    // Floating dockspaces with 1->2 tab transition need tabbar creation.
    const bool isFloating = IsFloatingDockspace(this);
    if (isFloating)
    {
        LeafView preView = ResolveLeafByPath(leafPath);
        if (preView.leaf && preView.tabBar)
        {
            size_t tabCount = 0;
            for (auto& ch : preView.tabBar->GetChildren())
                if (ch->HasClass("tab")) ++tabCount;
            if (tabCount <= 1)
            {
                if (!m_Model->DockAsTabInLeafByPath(leafPath, panelId))
                    return false;
                m_Model->ActivateTab(panelId);
                Fallback(DockPatchFallbackReason::FloatingTabbarTransition);
                return false;
            }
        }
        else if (preView.leaf && !preView.tabBar)
        {
            // Single-tab floating leaf with hidden tabbar -- need full rebuild.
            if (!m_Model->DockAsTabInLeafByPath(leafPath, panelId))
                return false;
            m_Model->ActivateTab(panelId);
            Fallback(DockPatchFallbackReason::FloatingTabbarTransition);
            return false;
        }
    }

    // Mutate model.
    if (!m_Model->DockAsTabInLeafByPath(leafPath, panelId))
        return false;
    m_Model->ActivateTab(panelId);

    // Post-mutation: revalidate target path.
    const DockNode* postLeaf = m_Model->FindNodeByPath(leafPath);
    if (!postLeaf || !postLeaf->IsLeaf())
    {
        Fallback(DockPatchFallbackReason::TargetPathInvalidated);
        return false;
    }

    LeafView view = ResolveLeafByPath(leafPath);
    if (!view.leaf || !view.tabBar || !view.content)
    {
        Fallback(DockPatchFallbackReason::MissingUINodes);
        return false;
    }

    // Create new DockTab element.
    UIElement* panel = m_Model->GetPanel(panelId);
    std::string label = panelId;
    if (panel)
    {
        if (auto* dp = dynamic_cast<DockPanel*>(panel))
        {
            if (!dp->GetTitle().empty())
                label = dp->GetTitle();
        }
    }

    auto tab = std::make_unique<DockTab>();
    tab->AddClass("tab");
    tab->SetId(std::string("tab:") + panelId);
    tab->SetText(label);
    if (auto* dockTabBar = dynamic_cast<DockTabBar*>(view.tabBar))
        dockTabBar->AddTabChild(std::move(tab));
    else
        view.tabBar->AddChild(std::move(tab));

    ApplyActiveTabVisuals(view, panelId);
    view.tabBar->MarkDirty(ChildrenDirty | LayoutDirty);

    ++m_Instrumentation.tabAdditionPatches;
    return true;
}

DockspaceElement::~DockspaceElement()
{
    CancelQueuedRebuild();
}

void DockspaceElement::RequestRebuildFromModel()
{
    m_NeedsRebuild = true;
    MarkDirty(VisualDirty | ChildrenDirty | LayoutDirty);
    QueueRebuildWith(GetOwnerManager());
}

void DockspaceElement::OnOwnerManagerChanged(UIManager* owner)
{
    CancelQueuedRebuild();
    if (m_NeedsRebuild)
        QueueRebuildWith(owner);
}

void DockspaceElement::QueueRebuildWith(UIManager* owner)
{
    if (!owner)
        return;
    owner->RequestDockspaceRebuild(this);
    m_RebuildQueuedWith = UIManagerRef(owner);
}

void DockspaceElement::CancelQueuedRebuild()
{
    if (UIManager* queuedWith = m_RebuildQueuedWith.Get())
        queuedWith->CancelDockspaceRebuild(this);
    m_RebuildQueuedWith = UIManagerRef();
}

void DockspaceElement::RebuildFromModel() {
    m_NeedsRebuild = false;
    ++m_Instrumentation.fullRebuilds;

    m_DragGhost = nullptr; // About to be destroyed with children
    m_DragGhostLabel = nullptr;
    m_DragGhostUndockLabel = nullptr;
    m_DragGhostTab = nullptr;
    m_DragGhostBody = nullptr;

    // Clear existing children
    RemoveAllChildren();
    if (!m_Model) return;
    const DockNode* root = m_Model->GetRoot();
    if (!root) return;
    BuildFromNode(root, this, "");
    MarkDirty(ChildrenDirty | LayoutDirty | VisualDirty);

    // If debug is enabled, ensure overlay is present and updated immediately
    if (DockOverlay::IsDebugZonesEnabled()) {
        UIElement* overlayEl = FindById("dock-overlay"_sid);
        DockOverlay* ov = nullptr;
        if (!overlayEl) {
            auto ovNew = std::make_unique<DockOverlay>();
            ovNew->SetId("dock-overlay");
            ovNew->AddClass("overlay");
            ov = ovNew.get();
            AddChild(std::move(ovNew));
        } else {
            ov = dynamic_cast<DockOverlay*>(overlayEl);
        }
        if (ov) {
            UILayoutAccess::SetLastLayoutRect(*ov, GetLayoutX(), GetLayoutY(), GetLayoutWidth(), GetLayoutHeight());
            DockDropTarget dt; dt.Kind = DockDropTarget::TargetKind::None;
            ov->SetTargetZones(dt, *m_Model, GetLayoutWidth(), GetLayoutHeight());
        }
    }

    if (m_OnPostRebuild)
        m_OnPostRebuild();
}

void DockspaceElement::BuildFromNode(const DockNode* n, UIElement* parent, const std::string& path) {
    if (!n || !parent) return;
    if (n->IsLeaf()) {
        // Leaf container: vertical stack -> [tabbar][content]
        auto leaf = std::make_unique<DockLeaf>();
        leaf->AddClass("dock-leaf");
        leaf->SetId(std::string("leaf:") + path);
        struct RegisteredTab
        {
            const std::string* Id;
            UIElement* Panel;
        };
        std::vector<RegisteredTab> registeredTabs;
        for (const std::string& id : n->GetTabs())
        {
            if (UIElement* panel = m_Model->GetPanel(id))
                registeredTabs.push_back({&id, panel});
        }

        // A saved tab can register later. Keep its saved position in the model.
        const auto& activePanelId = n->GetActivePanelId();
        const auto active = std::ranges::find_if(registeredTabs, [&activePanelId](const RegisteredTab& tab) {
            return *tab.Id == activePanelId;
        });
        const auto shown = active != registeredTabs.end() ? active : registeredTabs.begin();
        const bool hideTabBar = registeredTabs.empty() || (IsFloatingDockspace(this) && registeredTabs.size() == 1);
        if (!hideTabBar)
        {
            auto bar = std::make_unique<DockTabBar>();
            bar->AddClass("tabbar");
            bar->SetId(std::string("tabbar:") + path);
            bar->SetAccentColor(m_AccentColor);
            for (auto entry = registeredTabs.begin(); entry != registeredTabs.end(); ++entry)
            {
                auto tab = std::make_unique<DockTab>();
                tab->AddClass("tab");
                tab->SetId(std::string("tab:") + *entry->Id);
                if (entry == shown)
                    tab->AddClass("active");
                const auto* panel = dynamic_cast<const DockPanel*>(entry->Panel);
                tab->SetText(panel && !panel->GetTitle().empty() ? panel->GetTitle() : *entry->Id);
                if (panel)
                    tab->SetIconClass(panel->GetTabIcon());
                bar->AddTabChild(std::move(tab));
            }
            leaf->AddChild(std::move(bar));
        }
        else if (!registeredTabs.empty())
        {
            leaf->AddClass("single-tab-floating");
        }

        auto content = std::make_unique<UIElement>();
        content->AddClass("dock-content");
        content->SetId(std::string("content:") + path);
        if (shown != registeredTabs.end())
        {
            content->AddClass("dock-content-" + *shown->Id);
            const auto* panel = dynamic_cast<const DockPanel*>(shown->Panel);
            if (panel && panel->WantsDockContentOverflowVisible())
            {
                content->AddClass("overflow-visible");
                leaf->AddClass("overflow-visible");
            }

            // Mount without transferring ownership.
            if (UIManager* owner = GetOwnerManager())
                shown->Panel->SetOwnerManager(owner);
            auto mount = std::make_unique<Mount>();
            mount->SetId(std::string("mount:") + *shown->Id);
            mount->AddClass("mount");
            mount->SetTarget(shown->Panel);
            content->AddChild(std::move(mount));
        }
        leaf->AddChild(std::move(content));

        parent->AddChild(std::move(leaf));
    } else if (n->IsSplit()) {
        // Split container with two weighted panes
        auto split = std::make_unique<SplitView>();
        split->AddClass("dock-split");
        const auto dir = n->GetSplitDirection();
        if (dir == DockPosition::Left || dir == DockPosition::Right) {
            split->AddClass("row");
        } else {
            // Add both 'column' and 'col' to match CSS rules
            split->AddClass("column");
            split->AddClass("col");
        }

        float ratio = std::max(0.0f, std::min(1.0f, n->GetSplitRatio()));
        auto first = std::make_unique<WeightedPane>(ratio);
        auto* firstPtr = first.get();
        auto second = std::make_unique<WeightedPane>(std::max(0.0f, 1.0f - ratio));
        auto* secondPtr = second.get();
        // Mark weighted panes so CSS can target them (no combinators supported)
        firstPtr->AddClass("pane");
        secondPtr->AddClass("pane");

        split->AddChild(std::move(first));
        // Splitter handle sits between the panes; id encodes path to this split
        auto handle = std::make_unique<Splitter>();
        handle->AddClass("splitter");
        if (dir == DockPosition::Left || dir == DockPosition::Right) {
            handle->AddClass("row");
        } else {
            // Add both 'column' and 'col' to match CSS rules
            handle->AddClass("column");
            handle->AddClass("col");
        }
        handle->SetId(std::string("split:") + path);
        split->AddChild(std::move(handle));
        split->AddChild(std::move(second));

        UIElement* splitPtr = split.get();
        parent->AddChild(std::move(split));

        // Recurse into panes (append '0' for first, '1' for second)
        BuildFromNode(n->First(), firstPtr, path + "0");
        BuildFromNode(n->Second(), secondPtr, path + "1");

        // Ensure split container exists in the hierarchy before children are processed further
        (void)splitPtr;
    }
}

void DockspaceElement::ResetLayoutDefault() {
    if (!m_Model) return;
    ClearMaximizedLayout();
    // Default layout:
    // Left = Top(Hierarchy | SceneView), Bottom(Assets); Right = Inspector
    auto root = DockNode::MakeSplit(DockPosition::Left, 0.8f);
    // Right: Inspector
    root->Second()->AddTab("Inspector");
    // Left: split Top/Bottom (Top 75%, Bottom 25%)
    root->First()->SetSplit(DockPosition::Top, 0.75f, DockNode::MakeLeaf(), DockNode::MakeLeaf());
    // Top: split Left/Right (Hierarchy | SceneView)
    root->First()->First()->SetSplit(DockPosition::Left, 0.25f, DockNode::MakeLeaf(), DockNode::MakeLeaf());
    // Assign panels
    root->First()->First()->First()->AddTab("Hierarchy");
    root->First()->First()->Second()->AddTab("SceneView");
    root->First()->Second()->AddTab("Assets");
    m_Model->SetRoot(std::move(root));
    RequestRebuildFromModel();
}

void DockspaceElement::SyncSplitRatiosFromUI()
{
    if (!m_Model)
        return;
    
    SyncSplitRatiosRecursive(this, "");
}

void DockspaceElement::SyncSplitRatiosRecursive(UIElement* el, const std::string& path)
{
    if (!el)
        return;
    
    // Check if this is a SplitView (contains WeightedPane children and a Splitter)
    // Structure: [WeightedPane (first)][Splitter][WeightedPane (second)]
    const auto& children = el->GetChildren();
    if (children.size() >= 3)
    {
        WeightedPane* paneA = dynamic_cast<WeightedPane*>(children[0].get());
        Splitter* splitter = dynamic_cast<Splitter*>(children[1].get());
        WeightedPane* paneB = dynamic_cast<WeightedPane*>(children[2].get());
        
        if (paneA && splitter && paneB)
        {
            // Extract split path from splitter ID (format: "split:<path>")
            const std::string& splitterId = splitter->GetId();
            const std::string prefix = "split:";
            if (splitterId.starts_with(prefix))
            {
                std::string splitPath = splitterId.substr(prefix.size());
                
                // Get the ratio from the first pane's flex weight
                float weightA = paneA->GetFlexWeight();
                float weightB = paneB->GetFlexWeight();
                float totalWeight = weightA + weightB;
                if (totalWeight > 1e-3f)
                {
                    float ratio = weightA / totalWeight;
                    ratio = std::max(0.0f, std::min(1.0f, ratio));
                    
                    // Update the model
                    m_Model->SetSplitRatioByPath(splitPath, ratio);
                }
            }
        }
    }
    
    // Recurse into children
    for (auto& child : children)
    {
        SyncSplitRatiosRecursive(child.get(), path);
    }
}

bool DockspaceElement::RegisterTabClick(const std::string& panelId, float x, float y)
{
    constexpr float kDoubleClickTolerancePx = 8.0f;
    const auto now = std::chrono::steady_clock::now();
    // Dock tabs can be recreated between clicks.
    const bool doubleClick = panelId == m_LastClickedTab &&
        (now - m_LastTabClickTime) < Platform::GetDoubleClickInterval() &&
        std::abs(x - m_LastTabClickX) <= kDoubleClickTolerancePx &&
        std::abs(y - m_LastTabClickY) <= kDoubleClickTolerancePx;
    if (doubleClick)
    {
        m_LastClickedTab.clear();
        return true;
    }

    m_LastClickedTab = panelId;
    m_LastTabClickTime = now;
    m_LastTabClickX = x;
    m_LastTabClickY = y;
    return false;
}

const DockNode* DockspaceElement::GetLayoutForPersistence() const
{
    if (m_SavedRoot)
        return m_SavedRoot.get();
    return m_Model ? m_Model->GetRoot() : nullptr;
}

bool DockspaceElement::ToggleMaximizeLeaf(const std::string& panelId)
{
    if (!m_Model)
        return false;

    if (m_SavedRoot)
    {
        m_Model->SetRoot(std::move(m_SavedRoot));
        m_Model->ActivateTab(panelId);
        RequestRebuildFromModel();
        return true;
    }

    std::string leafPath;
    const DockNode* leaf = m_Model->FindLeafContaining(panelId, leafPath);
    if (!leaf || !leaf->IsLeaf())
        return false;

    SyncSplitRatiosFromUI();
    m_SavedRoot = m_Model->TakeRoot();

    auto soloLeaf = DockNode::MakeLeaf();
    for (const auto& tab : leaf->GetTabs())
        soloLeaf->AddTab(tab);
    soloLeaf->ActivateTab(panelId);

    m_Model->SetRoot(std::move(soloLeaf));
    RequestRebuildFromModel();
    return true;
}

std::string DockspaceElement::FindPanelIdForElement(const UIElement* element) const
{
    if (!m_Model || !element)
        return {};

    auto isSameOrAncestor = [](const UIElement* candidate, const UIElement* target) -> bool {
        if (!candidate)
            return false;
        for (const UIElement* p = target; p != nullptr; p = p->GetParent())
        {
            if (p == candidate)
                return true;
        }
        return false;
    };

    auto search = [&](auto&& self, const DockNode* node) -> std::string {
        if (!node)
            return {};
        if (node->IsLeaf())
        {
            for (const std::string& tabId : node->GetTabs())
            {
                if (isSameOrAncestor(m_Model->GetPanel(tabId), element))
                    return tabId;
            }
            return {};
        }
        if (std::string found = self(self, node->First()); !found.empty())
            return found;
        return self(self, node->Second());
    };

    return search(search, m_Model->GetRoot());
}

void DockspaceElement::SetDropPreview(const DockDropTarget& target, float containerW, float containerH) {
    if (!m_Model) return;
    // Ensure overlay exists as a child
    UIElement* overlayEl = FindById("dock-overlay"_sid);
    DockOverlay* overlay = nullptr;
    if (!overlayEl) {
        auto ov = std::make_unique<DockOverlay>();
        ov->SetId("dock-overlay");
        ov->AddClass("overlay");
        overlay = ov.get();
        AddChild(std::move(ov));
    } else {
        overlay = dynamic_cast<DockOverlay*>(overlayEl);
    }
    if (!overlay) return;

    // The overlay may be added after the Yoga layout pass has already run for
    // this frame. Force its layout rect to cover the dockspace so primitive
    // generation doesn't skip it due to zero dimensions.
    UILayoutAccess::SetLastLayoutRect(*overlay, GetLayoutX(), GetLayoutY(), containerW, containerH);
    overlay->SetAccentColor(m_AccentColor);

    overlay->SetTargetZones(target, *m_Model, containerW, containerH);
}

void DockspaceElement::ClearDropPreview() {
    if (DockOverlay::IsDebugZonesEnabled() && m_Model) {
        // Ensure overlay exists and show debug-only zones
        UIElement* overlayEl = FindById("dock-overlay"_sid);
        DockOverlay* ov = nullptr;
        if (!overlayEl) {
            auto ovNew = std::make_unique<DockOverlay>();
            ovNew->SetId("dock-overlay");
            ovNew->AddClass("overlay");
            ov = ovNew.get();
            AddChild(std::move(ovNew));
        } else {
            ov = dynamic_cast<DockOverlay*>(overlayEl);
        }
        if (ov) {
            UILayoutAccess::SetLastLayoutRect(*ov, GetLayoutX(), GetLayoutY(), GetLayoutWidth(), GetLayoutHeight());
            DockDropTarget dt; dt.Kind = DockDropTarget::TargetKind::None; // debug bands only
            ov->SetTargetZones(dt, *m_Model, GetLayoutWidth(), GetLayoutHeight());
        }
    } else {
        if (UIElement* overlayEl = FindById("dock-overlay"_sid)) {
            if (auto* ov = dynamic_cast<DockOverlay*>(overlayEl)) {
                ov->Clear();
            }
        }
    }
}

void DockspaceElement::ShowDockDragGhost(const std::string& title, float mouseX, float mouseY, float tabW, float tabH)
{
    if (!m_DragGhost)
    {
        constexpr float kGhostW = 360.0f;
        constexpr float kGhostH = 200.0f;
        constexpr float kBorder = 2.0f;

        // Use actual source tab dimensions if provided, otherwise sensible defaults
        const float actualTabW = (tabW > 1.0f) ? tabW : 120.0f;
        const float actualTabH = (tabH > 1.0f) ? tabH : 30.0f;

        // Outer container — transparent, no background, no border.
        // Only the tab and body have visible surfaces so the area beside the tab is see-through.
        auto ghost = std::make_unique<UIElement>();
        ghost->SetId("dock-drag-ghost");
        ghost->SetOverlayLayer(OverlayLayer::DragPreview);
        ghost->Style()
            .Set(Style::Position, PositionType::Absolute)
            .Set(Style::PointerEvents, false)
            .Set(Style::ZIndex, 9400)
            .Set(Style::Width, StyleLength::Px(kGhostW))
            .Set(Style::Height, StyleLength::Px(actualTabH + kGhostH))
            .Set(Style::Opacity, 0.8f);

        constexpr uint32_t kGrayBorder = 0xFF555555u;
        constexpr uint32_t kTransparent = 0x00000000u;

        // Tab element — flush with the left edge of the ghost, matching source tab size
        auto tab = std::make_unique<UIElement>();
        tab->Style()
            .Set(Style::Position, PositionType::Absolute)
            .Set(Style::PositionLeft, StyleLength::Px(0.f))
            .Set(Style::PositionTop, StyleLength::Px(0.f))
            .Set(Style::BackgroundColor, 0xFF272727u)
            .Set(Style::Width, StyleLength::Px(actualTabW))
            .Set(Style::Height, StyleLength::Px(actualTabH))
            .Set(Style::Display, DisplayMode::Flex)
            .Set(Style::AlignItems, AlignItems::Center)
            .Set(Style::JustifyContent, JustifyContent::Center)
            .Set(Style::BorderRadius, CornerRadiiTLTRBRBL{4.f, 4.f, 0.f, 0.f})
            .Set(Style::BorderWidth, Box4{kBorder, kBorder, 0.f, kBorder}) // top, right, bottom=0, left
            .Set(Style::BorderColor, BorderColorsTRBL{kGrayBorder, kGrayBorder, kTransparent, kGrayBorder});
        UILayoutAccess::SetLastLayoutRect(*tab, 0, 0, actualTabW, actualTabH);
        m_DragGhostTab = tab.get();

        auto lbl = std::make_unique<Label>();
        lbl->SetText(title);
        lbl->Style()
            .Set(Style::FontSize, StyleLength::Px(11.f))
            .Set(Style::Color, 0xFFFFFFFFu);
        UILayoutAccess::SetLastLayoutRect(*lbl, 0, 0, actualTabW, actualTabH);
        m_DragGhostLabel = lbl.get();
        tab->AddChild(std::move(lbl));
        ghost->AddChild(std::move(tab));

        // Body area — below the tab, with border on all sides including top
        auto body = std::make_unique<UIElement>();
        body->Style()
            .Set(Style::Position, PositionType::Absolute)
            .Set(Style::PositionLeft, StyleLength::Px(0.f))
            .Set(Style::PositionTop, StyleLength::Px(actualTabH))
            .Set(Style::Width, StyleLength::Px(kGhostW))
            .Set(Style::Height, StyleLength::Px(kGhostH))
            .Set(Style::BackgroundColor, 0xFF222222u)
            .Set(Style::BorderWidth, Box4{kBorder, kBorder, kBorder, kBorder})
            .Set(Style::BorderColor, BorderColorsTRBL{kGrayBorder, kGrayBorder, kGrayBorder, kGrayBorder})
            .Set(Style::BorderRadius, CornerRadiiTLTRBRBL{0.f, 4.f, 4.f, 4.f})
            .Set(Style::Display, DisplayMode::Flex)
            .Set(Style::AlignItems, AlignItems::Center)
            .Set(Style::JustifyContent, JustifyContent::Center);
        UILayoutAccess::SetLastLayoutRect(*body, 0, actualTabH, kGhostW, kGhostH);
        m_DragGhostBody = body.get();

        // "Undock" label centered in the body, hidden by default
        auto undockLbl = std::make_unique<Label>();
        undockLbl->SetText("Undock");
        undockLbl->Style()
            .Set(Style::FontSize, StyleLength::Px(16.f))
            .Set(Style::Color, 0xFFFFFFFFu)
            .Set(Style::Display, DisplayMode::None);
        UILayoutAccess::SetLastLayoutRect(*undockLbl, 0, 0, kGhostW, kGhostH);
        m_DragGhostUndockLabel = undockLbl.get();
        body->AddChild(std::move(undockLbl));

        ghost->AddChild(std::move(body));

        m_DragGhost = ghost.get();

        // Add to root element so the ghost isn't clipped by the dockspace
        UIElement* root = this;
        while (root->GetParent())
            root = root->GetParent();
        root->AddChild(std::move(ghost));
    }

    UpdateDockDragGhostPosition(mouseX, mouseY);
}

static void ShiftGhostSubtree(UIElement* el, float dx, float dy)
{
    if (!el)
        return;
    UILayoutAccess::SetLastLayoutRect(*el, el->GetLayoutX() + dx, el->GetLayoutY() + dy,
                          el->GetLayoutWidth(), el->GetLayoutHeight());
    for (const auto& child : el->GetChildren())
        ShiftGhostSubtree(child.get(), dx, dy);
}

void DockspaceElement::UpdateDockDragGhostPosition(float mouseX, float mouseY)
{
    if (!m_DragGhost)
        return;

    // Ghost is a child of root, so use absolute coordinates directly
    float x = mouseX + 12.0f;
    float y = mouseY + 8.0f;

    m_DragGhost->Style()
        .Set(Style::PositionLeft, StyleLength::Px(x))
        .Set(Style::PositionTop, StyleLength::Px(y));

    // Shift the layout subtree from current position to desired position so the
    // immediate-mode render uses the correct coordinates this frame.  Do NOT use
    // a raw SetLastLayoutRect on the ghost alone — that desynchronises children
    // and fights with the Yoga solve on the next frame, causing flickering.
    const float dx = x - m_DragGhost->GetLayoutX();
    const float dy = y - m_DragGhost->GetLayoutY();
    ShiftGhostSubtree(m_DragGhost, dx, dy);
}

void DockspaceElement::SetDockDragGhostUndockMode(bool undocking)
{
    if (!m_DragGhost)
        return;

    constexpr uint32_t kGrayBorder = 0xFF555555u;
    const uint32_t accentBorder = m_AccentColor | 0xFF000000u; // ensure full alpha
    const uint32_t borderColor = undocking ? accentBorder : kGrayBorder;

    constexpr uint32_t kTransparent = 0x00000000u;

    m_DragGhost->Style()
        .Set(Style::Opacity, undocking ? 1.0f : 0.8f);
    if (m_DragGhostTab)
        m_DragGhostTab->Style()
            .Set(Style::BorderColor, BorderColorsTRBL{borderColor, borderColor, kTransparent, borderColor});
    if (m_DragGhostBody)
        m_DragGhostBody->Style()
            .Set(Style::BorderColor, BorderColorsTRBL{borderColor, borderColor, borderColor, borderColor});
    if (m_DragGhostUndockLabel)
        m_DragGhostUndockLabel->Style()
            .Set(Style::Display, undocking ? DisplayMode::Flex : DisplayMode::None);
}

void DockspaceElement::HideDockDragGhost()
{
    if (m_DragGhost)
    {
        if (UIElement* parent = m_DragGhost->GetParent())
            parent->RemoveChild(m_DragGhost);
        m_DragGhost = nullptr;
        m_DragGhostLabel = nullptr;
        m_DragGhostUndockLabel = nullptr;
        m_DragGhostTab = nullptr;
        m_DragGhostBody = nullptr;
    }
}
