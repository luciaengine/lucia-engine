#pragma once

#include "ECS/ModuleRegistration.h"
#include "Editor/Registries/PanelUpdateContext.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine
{
class UIElement;
}

namespace GameEngine::Editor
{
class EditorModuleRegistries;
class UndoRedoService;

/// Implement on a package panel to record edits in the editor's shared history.
class IPanelUndoRedo
{
public:
    virtual ~IPanelUndoRedo() = default;
    virtual void SetUndoRedoService(UndoRedoService* undo) = 0;
};

// What a package module registers to add a dockable panel to the editor —
// the module-facing mirror of the layout.uxml <DockablePanel> inventory row,
// with the editor-internal type key replaced by a factory. Consumed panels
// enter the same DockingManager id-space as built-in panels, so activation,
// tab drag/float, close, and saved layouts need no package-specific handling.
struct EditorPanelDescriptor
{
    std::string PanelId; // dock id, unique across the editor (e.g. "EZTreeStats")
    std::string Title;   // tab title; empty falls back to PanelId
    // CSS class for the tab icon; empty leaves the panel type's own
    // DeclaredTabIconClass() in charge rather than forcing no icon.
    std::string TabIconClass;
    // Panel content assets, resolved against AssetSourceAlias (typically the
    // registering package's mount). All empty = the factory builds its UI in
    // code. AssetBoundDockPanel is the matching panel-side consumer.
    std::string AssetSourceAlias;
    std::string LayoutAssetPath; // e.g. "Editor/UI/panels/EZTreeStatsPanel.uxml"
    std::string StyleAssetPath;  // e.g. "Editor/UI/panels/EZTreeStatsPanel.css"
    // Existing panel whose dock leaf receives this panel the first time it is
    // opened. Empty keeps the editor's generic package-panel placement.
    std::string DefaultDockAnchorPanelId;
    // Shows a button that opens the panel on the top toolbar until the user hides it
    // through the toolbar's right-click menu.
    bool ShowOnTopToolbarByDefault = false;
    // Creates the panel root — a DockPanel subclass, so the dock tab picks up
    // title/icon and close/drag behave like built-in panels.
    std::function<std::unique_ptr<UIElement>()> Factory;
};

// A panel TYPE a dock-config inventory row names (layout.uxml
// <DockablePanel type="...">): the editor builds every row of that type with
// this factory. The editor's own panel types register at startup
// (Panels/BuiltInPanelTypes); a package may register more, so its panels can
// appear in an authored layout like built-in ones.
struct EditorPanelTypeDescriptor
{
    std::string TypeKey; // e.g. "HierarchyPanel"
    std::function<std::unique_ptr<UIElement>()> Factory;
    // Per-frame work for every panel of this type; empty = none. It runs only
    // while the panel has a layout extent, unless UpdateWhenHidden: background
    // work (metric sampling, a poll that reveals the panel) that must continue
    // while the tab is hidden.
    std::function<void(UIElement& panel, const PanelUpdateContext& context)> Update;
    bool UpdateWhenHidden = false;
    // Where a panel of this type opens when it is not in the current layout:
    // as a tab in the dock leaf holding DefaultAnchorPanelId. Empty = the bottom
    // workspace stack (the leaf holding the Assets panel).
    std::string DefaultAnchorPanelId;
    // Above zero: open in a new split below the anchor's leaf instead of as a
    // tab in it; the anchor keeps this fraction of the height.
    float DefaultSplitBelowAnchorRatio = 0.0f;
    // Runs at the next UI safe point after the panel is shown or activated.
    std::function<void(UIElement& panel)> OnShown;
};

// A stylesheet a package contributes to the editor chrome, attached at the UI
// root rather than a panel subtree: tab icons, hierarchy-row classes, and
// inspector icon classes style elements that live outside any panel. Global
// stylesheets append after the editor theme, so package rules extend it
// (the CSS cascade here is file order).
struct EditorStyleSheetContribution
{
    std::string AssetSourceAlias;
    std::string StyleAssetPath; // e.g. "Editor/UI/EZTreeEditorChrome.css"
};

// A full-screen element a package contributes to the editor's main UI ROOT
// rather than the dock (import modals, wizard overlays). The editor attaches
// the factory's element to the root once per id; the element owns its own
// show/hide, and the module keeps whatever pointer its factory captured to
// drive it (the UI tree owns the element's lifetime).
struct EditorOverlayDescriptor
{
    std::string OverlayId; // unique across the editor (e.g. "unityImport.modal")
    std::function<std::unique_ptr<UIElement>()> Factory;
};

// Options for creating a dockable panel backed by a bundled offline web app
// (WebPanel with LoadBundledApp). Keeps WebPanel out of EditorSDK's public headers.
struct BundledWebAppPanelOptions
{
    std::string Title;
    std::string TabIconClass;
    std::filesystem::path AppDirectory;
    // Lowercase extensions with leading dot (e.g. ".png"). Empty keeps the default ".fig" restriction.
    std::vector<std::string> AllowedSaveExtensions;
    std::string SaveModalIdPrefix;
};

// Registration is main-thread (module loads + editor startup), matching the
// other editor registries. Module lifetime is loud no-unload: a module
// rebuild re-registers under the same id and the NEW descriptor wins
// (replace-forward); nothing is ever unregistered.
class EditorPanelRegistry
{
public:
    static EditorPanelRegistry& Get();

    void RegisterPanel(EditorPanelDescriptor descriptor);
    void RegisterEditorStyleSheet(EditorStyleSheetContribution contribution);
    void RegisterOverlay(EditorOverlayDescriptor descriptor);
    void RegisterPanelType(EditorPanelTypeDescriptor descriptor);

    bool TryGetPanel(std::string_view panelId, EditorPanelDescriptor& outDescriptor) const;
    std::vector<EditorPanelDescriptor> PanelSnapshot() const;
    std::vector<EditorStyleSheetContribution> StyleSheetSnapshot() const;
    std::vector<EditorOverlayDescriptor> OverlaySnapshot() const;
    std::vector<std::string> PanelIdsForModule(std::string_view moduleId) const;
    std::vector<std::string> OverlayIdsForModule(std::string_view moduleId) const;
    void RequeueModuleRegistrations(std::string_view moduleId);

    // Builds a panel of a registered type; null when no type is registered
    // under typeKey.
    std::unique_ptr<UIElement> CreatePanelOfType(std::string_view typeKey) const;
    bool TryGetPanelType(std::string_view typeKey, EditorPanelTypeDescriptor& outDescriptor) const;

    // The editor attaches consumers once its docking model + UI exist.
    // Entries registered before that (test hosts) are replayed on attach.
    // Later ones (the editor order: packages load at project open, long after
    // startup) wait for DeliverPendingRegistrations: a package registers from
    // its module's static initializers, under the OS loader lock, where the
    // consumer must not build a panel or destroy the one it replaces (a
    // destructor that joins a thread would deadlock on that lock).
    struct Consumers
    {
        std::function<void(const EditorPanelDescriptor&)> Panel;
        std::function<void(const EditorStyleSheetContribution&)> StyleSheet;
        std::function<void(const EditorOverlayDescriptor&)> Overlay;
    };
    void SetConsumers(Consumers consumers);
    // Hands the registrations made since the last call to the consumers, in
    // registration order per kind (stylesheets, then panels, then overlays);
    // a same-id re-registration is delivered once, with its latest descriptor.
    // The editor calls it once per update, on the main thread.
    void DeliverPendingRegistrations();
    // Same delivery contract as DeliverPendingRegistrations, but bounds panel
    // and overlay work per call so loading many packages does not stall one UI
    // frame. Always makes forward progress when work is pending. Returns true
    // when pending registrations remain for a subsequent call.
    bool DeliverPendingRegistrationsBudgeted(std::size_t maxPanels,
                                             std::chrono::milliseconds timeBudget);

    // Editor-installed service that shows/activates or closes a registered panel in the
    // dock. Modules call OpenPanel/ClosePanel from their own affordances (context menus,
    // inspector buttons, panel actions); without an installed handler it is a loud no-op.
    using PanelOpener = std::function<void(const std::string& panelId)>;
    using PanelCloser = std::function<void(const std::string& panelId)>;
    void SetPanelOpener(PanelOpener opener);
    void OpenPanel(std::string_view panelId) const;
    void SetPanelCloser(PanelCloser closer);
    void ClosePanel(std::string_view panelId) const;

    // Editor-installed factory that constructs a bundled offline web app panel
    // for Editor-kind package modules. Returns nullptr when unset.
    using BundledWebAppPanelFactory = std::function<std::unique_ptr<UIElement>(const BundledWebAppPanelOptions&)>;
    void SetBundledWebAppPanelFactory(BundledWebAppPanelFactory factory);
    std::unique_ptr<UIElement> CreateBundledWebAppPanel(const BundledWebAppPanelOptions& options) const;

    // C12 editor-kind unload refusal diagnostics: append a description of
    // every entry attributed to `moduleId` (registrations are stamped from the
    // loader's active-module bracket, ECS/ModuleRegistration.h). These entries
    // hold module code (panel factories) and pin the module's images mapped.
    void AppendModulePins(std::string_view moduleId, std::vector<std::string>& outPins) const;

private:
    friend class EditorModuleRegistries;

    EditorPanelRegistry() = default;

    /// Drops every panel, stylesheet, overlay and panel type stamped with `{moduleId, generation}`,
    /// including undelivered pending entries, before an aborted module image is unmapped.
    std::size_t PurgeModuleRegistrations(std::string_view moduleId, std::uint64_t generation);

    // Registration + the module stamp active when it was made (attribution is
    // registry bookkeeping — not part of the module-facing descriptor).
    struct PanelEntry
    {
        EditorPanelDescriptor Descriptor;
        ECS::ModuleRegistrationStamp Module;
    };
    struct StyleSheetEntry
    {
        EditorStyleSheetContribution Contribution;
        ECS::ModuleRegistrationStamp Module;
    };
    struct OverlayEntry
    {
        EditorOverlayDescriptor Descriptor;
        ECS::ModuleRegistrationStamp Module;
    };
    struct PanelTypeEntry
    {
        EditorPanelTypeDescriptor Descriptor;
        ECS::ModuleRegistrationStamp Module;
    };

    std::vector<PanelEntry> m_Panels;
    std::vector<StyleSheetEntry> m_StyleSheets;
    std::vector<OverlayEntry> m_Overlays;
    std::vector<PanelTypeEntry> m_PanelTypes;
    Consumers m_Consumers;
    // Registrations made while consumers were attached, not yet delivered.
    std::vector<std::string> m_PendingPanelIds;
    std::vector<EditorStyleSheetContribution> m_PendingStyleSheets;
    std::vector<std::string> m_PendingOverlayIds;
    PanelOpener m_PanelOpener;
    PanelCloser m_PanelCloser;
    BundledWebAppPanelFactory m_BundledWebAppPanelFactory;
};

} // namespace GameEngine::Editor
