#include "UI/EditorSearchBars.h"

#include "Editor/Settings/SettingsStore.h"
#include "UI/UIElement.h"
#include "UI/UIManager.h"

#include <algorithm>
#include <vector>

namespace GameEngine {

namespace {

using ElementRef = UIElement::WeakRef<>;

struct WeakRegisteredBar
{
    ElementRef SearchBar;
    ElementRef PlacementTarget;
};

// Weak: a reconcile or a rebuild can destroy a registered element before its owner unregisters it.
std::vector<WeakRegisteredBar> s_Bars;
std::vector<ElementRef> s_FocusTargets;
// The fields whose empty hint follows ShowIconAndHint (EditorSearchBars::RegisterHintTarget).
std::vector<ElementRef> s_HintTargets;
std::vector<UIElement*> s_RowIcons;

bool IsRegistered(const std::vector<ElementRef>& refs, const UIElement* element)
{
    return std::any_of(refs.begin(), refs.end(), [element](const ElementRef& ref) { return ref.Get() == element; });
}

// Removes `element` and every destroyed element. A null `element` removes only the destroyed ones.
void Remove(std::vector<ElementRef>& refs, const UIElement* element)
{
    std::erase_if(refs, [element](const ElementRef& ref)
    {
        const UIElement* alive = ref.Get();
        return !alive || alive == element;
    });
}

void RemoveBars(std::vector<WeakRegisteredBar>& bars, const UIElement* searchBar)
{
    std::erase_if(bars, [searchBar](const WeakRegisteredBar& entry)
    {
        const UIElement* alive = entry.SearchBar.Get();
        return !alive || alive == searchBar;
    });
}

} // namespace

bool EditorSearchBars::GetVisible()
{
    // Load on first access if not yet loaded
    if (!s_Loaded)
        LoadFromPreferences();
    return s_Visible;
}

void EditorSearchBars::SetVisible(bool visible)
{
    s_Visible = visible;
    s_Loaded = true;
    SaveToPreferences();
    RemoveBars(s_Bars, nullptr);

    for (const WeakRegisteredBar& registered : s_Bars)
    {
        if (UIElement* searchBar = registered.SearchBar.Get())
        {
            if (visible)
                searchBar->RemoveClass("hidden");
            else
                searchBar->AddClass("hidden");
        }
    }
}
bool EditorSearchBars::GetAtTop()
{
    if (!s_Loaded)
        LoadFromPreferences();
    return s_AtTop;
}

bool EditorSearchBars::GetAccentFocusOutline()
{
    if (!s_Loaded)
        LoadFromPreferences();
    return s_AccentFocusOutline;
}

void EditorSearchBars::SetAccentFocusOutline(bool enabled)
{
    s_AccentFocusOutline = enabled;
    s_Loaded = true;
    SaveToPreferences();
    Remove(s_FocusTargets, nullptr);

    for (const ElementRef& ref : s_FocusTargets)
    {
        UIElement* target = ref.Get();
        ApplyFocusOutline(target);
        target->MarkDirtySubtree(UIElement::StyleDirty | UIElement::VisualDirty);
    }
}

EditorSearchBars::Look EditorSearchBars::GetLook()
{
    if (!s_Loaded)
        LoadFromPreferences();
    return s_BorderedLook ? Look::Bordered : Look::Borderless;
}

void EditorSearchBars::SetLook(Look look)
{
    s_BorderedLook = look == Look::Bordered;
    s_Loaded = true;
    SaveToPreferences();
    RemoveBars(s_Bars, nullptr);
    for (const WeakRegisteredBar& registered : s_Bars)
    {
        if (UIElement* searchBar = registered.SearchBar.Get())
            ApplyLook(searchBar);
    }
}

bool EditorSearchBars::GetShowIconAndHint()
{
    if (!s_Loaded)
        LoadFromPreferences();
    return s_ShowIconAndHint;
}

void EditorSearchBars::SetShowIconAndHint(bool show)
{
    s_ShowIconAndHint = show;
    s_Loaded = true;
    SaveToPreferences();
    std::erase_if(s_HintTargets, [](const UIElement::WeakRef<UIElement>& target) { return !target.Get(); });
    for (const UIElement::WeakRef<UIElement>& target : s_HintTargets)
    {
        UIElement* field = target.Get();
        ApplyHint(field);
        // The hint rule matches a descendant of the field, so the field's subtree restyles.
        field->MarkDirtySubtree(UIElement::StyleDirty | UIElement::VisualDirty);
    }
    for (UIElement* icon : s_RowIcons)
        ApplyRowIcon(icon);
}

void EditorSearchBars::SetAtTop(bool atTop)
{
    s_AtTop = atTop;
    s_Loaded = true;
    SaveToPreferences();
    RemoveBars(s_Bars, nullptr);

    std::vector<UIManager*> managersToRefresh;
    for (const WeakRegisteredBar& registered : s_Bars)
    {
        UIElement* bar = registered.PlacementTarget.Get();
        if (!bar)
            continue;
        ApplyPlacement(bar);

        UIElement* dirtyRoot = bar->GetParent() ? bar->GetParent() : bar;
        dirtyRoot->MarkDirtySubtree(
            UIElement::StyleDirty | UIElement::LayoutDirty | UIElement::VisualDirty);

        UIManager* manager = bar->GetOwnerManager();
        if (manager && std::find(managersToRefresh.begin(), managersToRefresh.end(), manager) ==
                           managersToRefresh.end())
            managersToRefresh.push_back(manager);
    }

    for (UIManager* manager : managersToRefresh)
        manager->RequestRelayout();
}

void EditorSearchBars::Register(UIElement* searchBar)
{
    RegisterHosted(searchBar, searchBar);
}

void EditorSearchBars::RegisterHosted(UIElement* searchBar, UIElement* placementHost)
{
    if (!searchBar || !placementHost)
        return;
    AddBar(searchBar, placementHost);
}

void EditorSearchBars::RegisterInToolbar(UIElement* searchBar)
{
    if (searchBar)
        AddBar(searchBar, nullptr);
}

void EditorSearchBars::AddBar(UIElement* searchBar, UIElement* placementHost)
{
    if (!s_Loaded)
        LoadFromPreferences();

    // Ensure the bar matches current global state immediately.
    if (!s_Visible)
        searchBar->AddClass("hidden");
    else
        searchBar->RemoveClass("hidden");
    ApplyPlacement(placementHost);
    ApplyLook(searchBar);
    RegisterFocusTarget(searchBar);

    RemoveBars(s_Bars, nullptr);
    auto it = std::find_if(s_Bars.begin(), s_Bars.end(),
                           [searchBar](const WeakRegisteredBar& registered)
                           { return registered.SearchBar.Get() == searchBar; });
    if (it == s_Bars.end())
        s_Bars.push_back({UIElement::MakeWeakRef(searchBar), UIElement::MakeWeakRef(placementHost)});
    else
        it->PlacementTarget = UIElement::MakeWeakRef(placementHost);
}

void EditorSearchBars::RegisterFocusTarget(UIElement* searchBar)
{
    if (!searchBar)
        return;
    if (!s_Loaded)
        LoadFromPreferences();
    ApplyFocusOutline(searchBar);
    Remove(s_FocusTargets, nullptr);
    if (!IsRegistered(s_FocusTargets, searchBar))
        s_FocusTargets.push_back(UIElement::MakeWeakRef(searchBar));
}

void EditorSearchBars::UnregisterFocusTarget(UIElement* searchBar)
{
    Remove(s_FocusTargets, searchBar);
}

void EditorSearchBars::ApplyFocusOutline(UIElement* searchBar)
{
    if (!searchBar)
        return;
    if (s_AccentFocusOutline)
        searchBar->AddClass("search-accent-focus");
    else
        searchBar->RemoveClass("search-accent-focus");
}

void EditorSearchBars::RegisterRowIcon(UIElement* icon)
{
    if (!icon)
        return;
    if (!s_Loaded)
        LoadFromPreferences();
    ApplyRowIcon(icon);
    if (std::find(s_RowIcons.begin(), s_RowIcons.end(), icon) == s_RowIcons.end())
        s_RowIcons.push_back(icon);
}

void EditorSearchBars::RegisterHintTarget(UIElement* searchField)
{
    if (!searchField)
        return;
    if (!s_Loaded)
        LoadFromPreferences();
    ApplyHint(searchField);
    s_HintTargets.push_back(UIElement::MakeWeakRef(searchField));
}

void EditorSearchBars::UnregisterRowIcon(UIElement* icon)
{
    s_RowIcons.erase(std::remove(s_RowIcons.begin(), s_RowIcons.end(), icon), s_RowIcons.end());
}

void EditorSearchBars::ApplyLook(UIElement* searchBar)
{
    if (s_BorderedLook)
        searchBar->AddClass("search-bar-bordered");
    else
        searchBar->RemoveClass("search-bar-bordered");
}

void EditorSearchBars::ApplyHint(UIElement* searchBar)
{
    if (s_ShowIconAndHint)
        searchBar->RemoveClass("search-bar-no-hint");
    else
        searchBar->AddClass("search-bar-no-hint");
}

void EditorSearchBars::ApplyRowIcon(UIElement* icon)
{
    if (s_ShowIconAndHint)
        icon->RemoveClass("search-row-icon-hidden");
    else
        icon->AddClass("search-row-icon-hidden");
}

void EditorSearchBars::ApplyPlacement(UIElement* placementTarget)
{
    if (!placementTarget)
        return;

    if (s_AtTop)
        placementTarget->AddClass("search-bar-at-top");
    else
        placementTarget->RemoveClass("search-bar-at-top");

    UIElement* parent = placementTarget->GetParent();
    if (!parent)
        return;

    if (s_AtTop)
        parent->AddClass("search-bars-at-top");
    else
        parent->RemoveClass("search-bars-at-top");
}

void EditorSearchBars::Unregister(UIElement* searchBar)
{
    if (!searchBar)
        return;

    RemoveBars(s_Bars, searchBar);
    UnregisterFocusTarget(searchBar);
}
void EditorSearchBars::LoadFromPreferences()
{
    auto prefs = Editor::OpenEditorPreferences();
    std::string err;
    prefs.Load(&err);

    prefs.TryGetBool("ui.searchBarsVisible", s_Visible);
    prefs.TryGetBool("ui.searchBarsAtTop", s_AtTop);
    prefs.TryGetBool("ui.searchBarsAccentFocusOutline", s_AccentFocusOutline);
    prefs.TryGetBool("ui.searchBarsBorderedLook", s_BorderedLook);
    prefs.TryGetBool("ui.searchBarsShowIconAndHint", s_ShowIconAndHint);
    s_Loaded = true;
}

void EditorSearchBars::SaveToPreferences()
{
    auto prefs = Editor::OpenEditorPreferences();
    std::string err;
    prefs.Load(&err); // Load existing to preserve other settings

    prefs.SetBool("ui.searchBarsVisible", s_Visible);
    prefs.SetBool("ui.searchBarsAtTop", s_AtTop);
    prefs.SetBool("ui.searchBarsAccentFocusOutline", s_AccentFocusOutline);
    prefs.SetBool("ui.searchBarsBorderedLook", s_BorderedLook);
    prefs.SetBool("ui.searchBarsShowIconAndHint", s_ShowIconAndHint);
    prefs.Save(&err);
}

} // namespace GameEngine
