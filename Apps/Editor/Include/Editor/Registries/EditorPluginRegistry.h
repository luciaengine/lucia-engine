#pragma once

#include "ECS/ECS.h"
#include "ECS/ModuleRegistration.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3F64.h"
#include "PluginAPI/EnginePlugin.h"
#include "Platform/ContextMenu.h"
#include "Rendering/Core/Handle.h"
#include "Types/FlatMap.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine
{
struct EditorContext;
class UIElement;
class UIManager;
namespace Mathematics
{
struct WorldRay;
struct WorldPosition;
}
namespace Rendering::RenderGraph
{
class RGFrame;
struct RGTexture;
}
} // namespace GameEngine

namespace GameEngine::Editor
{
struct GameCameraFrame;
struct GamePicture;
class GameViewSnapshots;
class SessionDirections;
class IProjectBackups;
class EditorChangeNotifications;
class EditorModuleRegistries;
class UndoRedoService;

struct EditorSceneViewCameraSnapshot
{
    Mathematics::Vector3F64 Eye{0.0, 0.0, 0.0};
    Mathematics::Vector3F64 Right{1.0, 0.0, 0.0};
    Mathematics::Vector3F64 Up{0.0, 1.0, 0.0};
    Mathematics::Vector3F64 Forward{0.0, 0.0, 1.0};
    float FovYDeg = 60.0f;
    float OrthoHalfHeight = 5.0f;
    float NearClip = 0.1f;
    float FarClip = 2000.0f;
    std::uint32_t ViewportWidth = 1280;
    std::uint32_t ViewportHeight = 720;
    bool Orthographic = false;
};

struct EditorViewportState
{
    bool SceneViewVisible = false;
    bool GameViewVisible = false;
    bool GameViewHasInputFocus = false;
    bool SceneViewMouseCaptured = false;
};

struct HierarchyContextMenuContext
{
    ECS::World* World = nullptr;
    ECS::EntityHandle TargetEntity{};
    bool HasTargetEntity = false;
    const EditorContext* EditorCtx = nullptr;
};

struct HierarchyCommandContext
{
    ECS::World* World = nullptr;
    ECS::EntityHandle TargetEntity{};
    bool HasTargetEntity = false;
    /// The entities the command acts on: the selection when it holds TargetEntity, TargetEntity alone
    /// otherwise; for a key, the selection.
    std::vector<ECS::EntityHandle> TargetEntities;
    const EditorContext* EditorCtx = nullptr;
    EditorChangeNotifications* ChangeNotifications = nullptr;
    UndoRedoService* Undo = nullptr;
    /// An element of the panel that ran the command. A command that opens a dialog attaches it to
    /// the root of this element's window, so the dialog covers the whole window.
    UIElement* DialogHost = nullptr;

    std::function<void(ECS::EntityHandle)> SelectEntity;
    std::function<void(ECS::EntityHandle)> NotifyEntityCreated;
    std::function<void()> NotifyWorldStructureChanged;
    /// Selects the asset file at the path in the Assets panel and shows it there.
    std::function<void(const std::filesystem::path&)> PingAsset;
};

// One draw the scene-view selection/hover outline mask should render for a
// plugin-owned entity (runtime-generated meshes the generic MeshRenderer path
// cannot see). The plugin resolves everything itself against Engine.dll —
// mesh registry validity, textures (RenderServices), wind — and hands the
// editor pure data; the editor owns pipelines, palettes and submission.
struct SelectionMaskPart
{
    uint64_t MeshGpuHandleId = 0; // raw MeshGPUHandle id (0 = mesh not built)
    bool AllowSkinning = false;
    // A live vegetation row uses the same transform and material as the color pass.
    uint32_t PlantInstance = UINT32_MAX;
    Rendering::TextureHandle AlphaTexture{}; // valid handle enables alpha-tested masking
    float AlphaCutoff = 0.5f;
    Mathematics::Vector2 UvScale{1.0f, 1.0f};
    Mathematics::Vector2 UvOffset{0.0f, 0.0f};
    float WindStrength[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float WindParams[4] = {0.0f, 1.0f, 1.0f, 0.0f};
    float WindSeed = 0.0f;
};

// Main-thread host services borrowed until OnEditorShutdown. Packages own their
// jobs and panels; the host owns scene lifetime and selection semantics.
struct NativePanelHost
{
    void* Window = nullptr;
    float UiScale = 1.0f;
};

/// Access to the main game surface without moving or focusing an OS window.
struct GameWorkspace
{
    std::function<UIElement*()> MainRoot;
    std::function<UIElement*(const std::string&)> Panel;
    std::function<void(bool)> ShowGameOverlay;
    IProjectBackups* Backups = nullptr;
    std::function<void()> TogglePlay;
    std::function<void()> Undo;
    std::function<void(UIElement&)> Invite;
    std::function<size_t()> ParticipantCount;
    std::function<bool()> CanOpenRoom;
    std::function<void()> OpenRoom;
    std::function<bool(GamePicture&)> GetPicture;
    std::function<bool(const Mathematics::WorldRay&, Mathematics::WorldPosition&)> PickSurface;
};

struct EditorHostServices
{
    using RenderGraphTickFn =
        std::function<void(uint64_t windowId, UIManager* ui, Rendering::RenderGraph::RGFrame& frame)>;
    using RenderGraphReleaseFn = std::function<void()>;

    EditorChangeNotifications* ChangeNotifications = nullptr;
    std::function<uint64_t(RenderGraphTickFn tick, RenderGraphReleaseFn release)> RegisterRenderGraphTick;
    std::function<void(uint64_t handle)> UnregisterRenderGraphTick;
    std::function<std::vector<uint64_t>()> SelectedEntityIds;
    std::function<bool()> CanWriteScene;
    UndoRedoService* Undo = nullptr;
    std::function<bool(GameCameraFrame&)> GetGameViewCamera;
    std::function<bool()> IsPlayingOrPaused;
    std::function<bool()> IsPaused;
    std::function<bool(uint64_t windowId, uint32_t& outW, uint32_t& outH)> GetViewportSize;
    std::function<bool(uint64_t windowId, EditorViewportState& outState)> GetViewportState;
    std::function<void(uint64_t windowId, bool active)> SetExternalGameViewActive;
    std::function<void(uint64_t windowId, bool active)> SetExternalViewportOverride;
    std::function<bool(uint64_t windowId, EditorSceneViewCameraSnapshot& outCamera)> GetSceneViewCamera;
    std::function<void(uint64_t windowId, double eyeX, double eyeY, double eyeZ, float yawDeg, float pitchDeg,
                       float distance)>
        SetSceneViewCameraPose;
    std::function<void(uint64_t windowId, Rendering::RenderGraph::RGFrame& frame,
                       Rendering::RenderGraph::RGTexture colorTarget)>
        DeclareExternalSceneOverlaysRG;
    std::function<bool(std::string_view)> IsModuleAvailable;
    // Empty while a Lucia modal covers this window or the manager is unmounted.
    std::function<NativePanelHost(UIManager*)> NativeHostForPanel;
    SessionDirections* Directions = nullptr;
    GameViewSnapshots* GameSnapshots = nullptr;
    GameWorkspace Workspace;
};

/// The answer of a plugin command that waits on work off the main thread. The debug server
/// calls it once per editor update, on the main thread, until it returns true with the answer
/// in `result`. The work ends on its own deadline: the server does not time it out.
using DeferredCommandPoll = std::function<bool(nlohmann::json& result)>;

enum class EditorPlayModePhase : uint8_t
{
    Edit = 0,
    EnteringPlay,
    Play,
    Paused,
    ExitingPlay,
    ChangeReview,
};

class IEditorPlugin
{
public:
    virtual ~IEditorPlugin() = default;

    virtual const Plugins::PluginDescriptor& GetDescriptor() const = 0;

    virtual void RegisterInspectors() {}
    virtual void OnEditorAttach(const EditorHostServices&) {}
    virtual void OnEditorUpdate() {}
    virtual void OnSceneInvalidated() {}
    virtual void OnPlayModeStateChanged(EditorPlayModePhase phase)
    {
        if (phase == EditorPlayModePhase::EnteringPlay || phase == EditorPlayModePhase::ExitingPlay)
            OnSceneInvalidated();
    }
    virtual void OnEditorShutdown() {}
    virtual bool TryInvokeCommand(std::string_view, const nlohmann::json&, nlohmann::json&) { return false; }
    /// Starts a command that answers later: sets `poll` and returns true for a method the plugin
    /// owns. A plugin that stops keeps answering its started commands.
    virtual bool TryStartDeferredCommand(std::string_view, const nlohmann::json&, DeferredCommandPoll&)
    {
        return false;
    }
    virtual void BuildHierarchyContextMenu(ContextMenuBuilder& /*builder*/,
                                           const HierarchyContextMenuContext& /*context*/) {}
    virtual bool HandleHierarchyCommand(uint32_t /*commandId*/,
                                        const HierarchyCommandContext& /*context*/)
    {
        return false;
    }
    /// The Hierarchy command that the key `key` with `mods` runs while the Hierarchy has focus, as its
    /// menu entry runs it; 0 for a key the plugin does not bind.
    virtual uint32_t HierarchyCommandForKey(int /*key*/, int /*mods*/) const { return 0; }
    // Selection/hover outline contribution for entities whose rendered meshes
    // are plugin-generated. Append zero or more parts; entities the plugin
    // does not own must be left untouched.
    // The outline dispatch runs per hovered/selected entity, so it is
    // capability-gated: a plugin that implements CollectSelectionMaskParts
    // must also return true here or it is never consulted.
    virtual bool ContributesSelectionMask() const { return false; }
    virtual void CollectSelectionMaskParts(ECS::World& /*world*/,
                                           ECS::EntityHandle /*entity*/,
                                           std::vector<SelectionMaskPart>& /*outParts*/) {}

    /// A mounted workspace can approve or cancel a normal editor quit on the main thread.
    virtual bool HasCloseConfirmation() const { return false; }
    virtual void ConfirmClose(std::function<void(bool)> done) { done(true); }
};

class EditorPluginRegistry
{
public:
    using EnabledResolver = std::function<bool(std::string_view pluginId, bool defaultEnabled)>;

    static EditorPluginRegistry& Get();

    void RegisterPlugin(IEditorPlugin& plugin);
    void AttachHost(EditorHostServices services);
    void Update();
    void InvalidateScene();
    void NotifyPlayModeStateChanged(EditorPlayModePhase phase);
    void Shutdown();
    bool TryInvokeCommand(std::string_view method, const nlohmann::json& parameters,
                          nlohmann::json& result);
    /// IEditorPlugin::TryStartDeferredCommand on the first available, enabled plugin that owns
    /// `method`.
    bool TryStartDeferredCommand(std::string_view method, const nlohmann::json& parameters,
                                 DeferredCommandPoll& poll);
    std::vector<IEditorPlugin*> GetPlugins() const;
    std::vector<IEditorPlugin*> GetEnabledPlugins() const;

    void SetEnabledResolver(EnabledResolver resolver);
    bool IsEnabled(const Plugins::PluginDescriptor& descriptor) const;
    bool IsEnabled(std::string_view pluginId, bool defaultEnabled = true) const;

    // Drops the memoized per-plugin enabled states and the derived selection
    // mask contributor list. Call when the answers' source changes — project
    // open (enablement lives in the project's settings file) or a future
    // enablement toggle. Resolution is otherwise cached: the resolver reads
    // settings from disk, which must never happen on per-frame paths.
    void InvalidateEnabledCache();

    // Synchronously shuts down any attached plugins owned by `moduleId`.
    void DeactivateModulePlugins(std::string_view moduleId);

    void RegisterInspectors();
    void BuildHierarchyContextMenu(ContextMenuBuilder& builder,
                                   const HierarchyContextMenuContext& context);
    bool HandleHierarchyCommand(uint32_t commandId,
                                const HierarchyCommandContext& context);
    /// The command the first enabled plugin binds to `key` with `mods` in the Hierarchy; 0 when none does.
    uint32_t HierarchyCommandForKey(int key, int mods) const;
    void CollectSelectionMaskParts(ECS::World& world,
                                   ECS::EntityHandle entity,
                                   std::vector<SelectionMaskPart>& outParts);

    // C12 editor-kind unload refusal diagnostics: append a description of
    // every plugin attributed to `moduleId` (the plugin object and all of its
    // hook code live in the module's image and pin it mapped).
    void AppendModulePins(std::string_view moduleId, std::vector<std::string>& outPins) const;

private:
    friend class EditorModuleRegistries;

    EditorPluginRegistry() = default;

    /// Drops every plugin stamped with `{moduleId, generation}` before an aborted module image is
    /// unmapped, without calling virtual methods on the dropped plugin. Returns the count purged.
    std::size_t PurgeModulePlugins(std::string_view moduleId, std::uint64_t generation);

    // Registration + the module stamp active when it was made (mirrors
    // Plugins::EnginePluginRegistry::Entry).
    struct Entry
    {
        IEditorPlugin* Plugin = nullptr;
        // Copied at registration: a purge reads the id without a call into the plugin.
        std::string PluginId;
        ECS::ModuleRegistrationStamp Module;
        bool Attached = false;
    };

    const std::vector<IEditorPlugin*>& MaskContributors() const;
    // Attached, enabled, and its module available: a command may run on it.
    bool IsDispatchable(const Entry& entry) const;

    std::vector<Entry> m_Plugins;
    EditorHostServices m_HostServices;
    bool m_HostAttached = false;
    EnabledResolver m_EnabledResolver;
    // Memoized IsEnabled answers keyed by plugin id, plus the derived
    // enabled-and-contributing list the per-entity outline dispatch iterates.
    // mutable: filled lazily from const accessors on the main thread — the
    // same single-thread contract as registration.
    mutable FlatMap<std::string, bool> m_EnabledCache;
    mutable std::vector<IEditorPlugin*> m_MaskContributors;
    mutable bool m_MaskContributorsDirty = true;
    // Editor-kind package modules load after the editor's one-time inspector
    // registration pass; once that pass has run, late registrations replay it
    // for themselves. Registrations are main-thread (module loads + editor
    // startup), matching the rest of this registry.
    bool m_InspectorsRegistered = false;
};

} // namespace GameEngine::Editor
