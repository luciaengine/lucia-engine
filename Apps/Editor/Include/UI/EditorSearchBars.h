#pragma once

namespace GameEngine {

class UIElement;

// Central place for editor-wide search bar visibility.
// Panels can register their search bar root element to allow live show/hide updates.
// Visibility setting is persisted in Editor preferences (Preferences.json).
//
// The registry holds each element weakly: an element that a reconcile or a rebuild destroys drops
// out by itself. Unregister an element that stays alive but leaves the settings' reach.
class EditorSearchBars {
public:
    static bool GetVisible();
    static void SetVisible(bool visible);
    static bool GetAtTop();
    static void SetAtTop(bool atTop);
    static bool GetAccentFocusOutline();
    static void SetAccentFocusOutline(bool enabled);

    // The look of a registered search bar: the editor's own, or a field fill with a subtle border.
    enum class Look
    {
        Borderless,
        Bordered,
    };
    static Look GetLook();
    static void SetLook(Look look);

    // The icon at the left of a search row and the "Search" hint of an empty field. Off by default.
    static bool GetShowIconAndHint();
    static void SetShowIconAndHint(bool show);

    static void Register(UIElement* searchBar);
    // A search bar that sits inside a host row, where the host is what the top/bottom
    // setting moves: visibility and focus styling follow the search bar, the placement
    // classes go on the host (search-bar-at-top on it, search-bars-at-top on its parent).
    static void RegisterHosted(UIElement* searchBar, UIElement* placementHost);
    // A search bar in a panel toolbar: it follows the fill and the look, and the focus outline,
    // but stays in its toolbar when Search Bars at Top changes.
    static void RegisterInToolbar(UIElement* searchBar);
    static void Unregister(UIElement* searchBar);
    static void RegisterFocusTarget(UIElement* searchBar);
    static void UnregisterFocusTarget(UIElement* searchBar);
    // An icon at the left of a search row. It is hidden while ShowIconAndHint is off.
    static void RegisterRowIcon(UIElement* icon);
    // A search field whose empty "Search" hint follows ShowIconAndHint. The registry keeps a weak
    // reference, so a destroyed field needs no unregister.
    static void RegisterHintTarget(UIElement* searchField);
    static void UnregisterRowIcon(UIElement* icon);
    
    // Load visibility setting from preferences
    static void LoadFromPreferences();

private:
    struct RegisteredBar
    {
        UIElement* SearchBar = nullptr;
        // Null for a toolbar bar, which the top/bottom setting does not move.
        UIElement* PlacementTarget = nullptr;
    };

    static void AddBar(UIElement* searchBar, UIElement* placementHost);

    static void ApplyPlacement(UIElement* placementTarget);
    static void ApplyFocusOutline(UIElement* searchBar);
    static void ApplyLook(UIElement* searchBar);
    static void ApplyHint(UIElement* searchBar);
    static void ApplyRowIcon(UIElement* icon);
    static void SaveToPreferences();

    static inline bool s_Visible = false;
    static inline bool s_AtTop = false;
    static inline bool s_AccentFocusOutline = true;
    static inline bool s_BorderedLook = false;
    static inline bool s_ShowIconAndHint = false;
    static inline bool s_Loaded = false;
};

} // namespace GameEngine
