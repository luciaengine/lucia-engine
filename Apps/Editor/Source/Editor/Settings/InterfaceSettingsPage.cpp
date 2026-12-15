#include "Editor/Settings/InterfaceSettingsPage.h"

#include "Editor/Settings/EditorSettingsRegistry.h"
#include "Editor/Settings/SettingsStore.h"
#include "EditorContextMenu/ContextMenuBackendPolicy.h"

#include <string>
#include <vector>
#include <utility>

namespace GameEngine::Editor
{
namespace
{

// The panel persists the row's value under this key; it is read back at
// registration below, because the row's Set only fires once the page is opened
// and menus must not wait for that.
constexpr const char* kContextMenuBackendPrefKey = "interface.contextMenuBackend";
constexpr const char* kContextMenuKeepOpenPrefKey = "interface.contextMenuKeepOpenOnToggle";
constexpr const char* kContextMenuWiderSubmenusPrefKey = "interface.contextMenuWiderSubmenus";

constexpr const char* kIconStyleKey = "interface.contextMenuIconStyle";
constexpr const char* kToolbarColoredIconsKey = "ui.toolbar.coloredIcons";
bool s_ColoredToolbarIcons = false;
constexpr const char* kCurrentIcons = "Current";
constexpr const char* kColoredIcons = "Colored";

constexpr const char* kBackendBuiltIn = "builtin";
constexpr const char* kBackendNative = "native";

const char* BackendValue(ContextMenuBackend backend)
{
    return backend == ContextMenuBackend::Native ? kBackendNative : kBackendBuiltIn;
}

ContextMenuBackend BackendFromValue(const std::string& value)
{
    return value == kBackendNative ? ContextMenuBackend::Native : ContextMenuBackend::BuiltIn;
}

void ApplyColoredIcons(bool enabled)
{
    if (GetColoredContextMenuIcons() == enabled)
        return;
    SetColoredContextMenuIcons(enabled);
    InterfaceColoredIconsChanged().Invoke(enabled);
}

void ApplyStoredValues()
{
    SettingsStore prefs = OpenEditorPreferences();
    std::string error;
    prefs.Load(&error);

    std::string backend;
    if (prefs.TryGetString(kContextMenuBackendPrefKey, backend))
        SetContextMenuBackend(BackendFromValue(backend));

    std::string iconStyle;
    const bool hasIconStyle = prefs.TryGetString(kIconStyleKey, iconStyle);
    ApplyColoredIcons(!hasIconStyle || iconStyle != kCurrentIcons);
    prefs.TryGetBool(kToolbarColoredIconsKey, s_ColoredToolbarIcons);

    bool keepOpen = true;
    if (prefs.TryGetBool(kContextMenuKeepOpenPrefKey, keepOpen))
        SetContextMenuKeepOpenOnToggle(keepOpen);

    bool widerSubmenus = false;
    if (prefs.TryGetBool(kContextMenuWiderSubmenusPrefKey, widerSubmenus))
        SetContextMenuWiderSubmenus(widerSubmenus);
}

} // namespace

Event<bool>& InterfaceColoredIconsChanged()
{
    static Event<bool> changed;
    return changed;
}

bool GetColoredToolbarIcons()
{
    return s_ColoredToolbarIcons;
}

void RegisterInterfaceSettingsCategory()
{
    SettingsCategoryDescriptor interface_;
    interface_.CategoryId = "interface";
    interface_.Title = "Context Menus";
    interface_.Group = SettingsCategoryGroup::UIAppearance;
    interface_.SearchKeywords = "interface context menu native builtin popup right click appearance";
    interface_.Description = "Appearance and behavior of right-click menus.";

    SettingsFieldDescriptor backend;
    backend.Label = "Context Menus";
    backend.Tooltip =
        "Which implementation right-click menus use. Built-in draws the editor's own menu — "
        "identical on every platform and stylable like the rest of the UI. Native uses the "
        "operating system's menu where one exists (Windows, macOS); platforms without one fall "
        "back to Built-in. Applies to menus opened after the change.";
    backend.SearchKeywords = "context menu native builtin os popup right click";
    backend.PrefKey = kContextMenuBackendPrefKey;

    SettingsFieldDescriptor::DropdownField dropdown;
    dropdown.OptionsProvider = []
    {
        std::vector<SettingsFieldDescriptor::DropdownField::Option> options;
        options.push_back({kBackendBuiltIn, "Built-in"});
        if (NativeContextMenuAvailable())
            options.push_back({kBackendNative, "Native OS"});
        return options;
    };
    dropdown.DefaultValue = BackendValue(DefaultContextMenuBackend());
    dropdown.Get = [] { return std::string(BackendValue(GetContextMenuBackend())); };
    dropdown.Set = [](const std::string& value) { SetContextMenuBackend(BackendFromValue(value)); };
    backend.Control = std::move(dropdown);
    interface_.Fields.push_back(std::move(backend));

    SettingsFieldDescriptor icons;
    icons.Label = "Colored Icons";
    icons.Tooltip = "Use color accents in the menu bar, right-click menus, and for scene files in Assets.";
    icons.SearchKeywords = "icon style context menu icons color colored appearance";
    SettingsFieldDescriptor::ToggleField styles;
    styles.DefaultValue = true;
    styles.Get = [] { return GetColoredContextMenuIcons(); };
    styles.Set = [](bool enabled) {
        if (GetColoredContextMenuIcons() == enabled)
            return;
        auto prefs = OpenEditorPreferences();
        if (prefs.Load())
        {
            prefs.SetString(kIconStyleKey, enabled ? kColoredIcons : kCurrentIcons);
            prefs.Save();
        }
        ApplyColoredIcons(enabled);
    };
    icons.Control = std::move(styles);
    interface_.Fields.push_back(std::move(icons));

    SettingsFieldDescriptor keepOpen;
    keepOpen.Label = "Keep Menu Open When Toggling";
    keepOpen.Tooltip =
        "A click on a checkable choice keeps the menu open so several options "
        "can be set in one visit; commands still close it, as do clicking "
        "outside and Escape. Off restores close-on-every-click.";
    keepOpen.SearchKeywords = "context menu toggle sticky keep open selection check";
    keepOpen.PrefKey = kContextMenuKeepOpenPrefKey;
    SettingsFieldDescriptor::ToggleField keepOpenToggle;
    keepOpenToggle.DefaultValue = true;
    keepOpenToggle.Get = [] { return GetContextMenuKeepOpenOnToggle(); };
    keepOpenToggle.Set = [](bool value) { SetContextMenuKeepOpenOnToggle(value); };
    keepOpen.Control = std::move(keepOpenToggle);
    interface_.Fields.push_back(std::move(keepOpen));

    SettingsFieldDescriptor wider;
    wider.Label = "Wider Submenu Placement";
    wider.Tooltip =
        "Opens submenus a small gap past the parent panel's right edge. Off opens a "
        "submenu at its parent row's right edge, its first row level with the parent row.";
    wider.SearchKeywords = "submenu placement gap offset wider context menu alignment";
    wider.PrefKey = kContextMenuWiderSubmenusPrefKey;
    SettingsFieldDescriptor::ToggleField widerToggle;
    widerToggle.DefaultValue = false;
    widerToggle.Get = GetContextMenuWiderSubmenus;
    widerToggle.Set = SetContextMenuWiderSubmenus;
    wider.Control = std::move(widerToggle);
    interface_.Fields.push_back(std::move(wider));

    EditorSettingsRegistry::Get().RegisterCategory(std::move(interface_));
    SettingsCategoryDescriptor toolbar;
    toolbar.CategoryId = "toolbar";
    toolbar.Title = "Toolbar";
    toolbar.Group = SettingsCategoryGroup::UIAppearance;

    SettingsFieldDescriptor toolbarIcons;
    toolbarIcons.Label = "Colored Toolbar Icons";
    toolbarIcons.Tooltip = "Use color accents on the buttons in Lucia's top toolbar.";
    toolbarIcons.SearchKeywords = "icon color colored top toolbar appearance";
    toolbarIcons.PrefKey = kToolbarColoredIconsKey;
    SettingsFieldDescriptor::ToggleField toolbarIconColors;
    toolbarIconColors.DefaultValue = false;
    toolbarIconColors.Get = GetColoredToolbarIcons;
    toolbarIconColors.Set = [](bool enabled) { s_ColoredToolbarIcons = enabled; };
    toolbarIcons.Control = std::move(toolbarIconColors);
    toolbar.Fields.push_back(std::move(toolbarIcons));
    EditorSettingsRegistry::Get().RegisterCategory(std::move(toolbar));
    ApplyStoredValues();
}

} // namespace GameEngine::Editor
