#pragma once

#include "ECS/ECS.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Editor
{
class EditorChangeNotifications;
class IEditorCommand;

/// Cross-package event describing lifecycle transitions of a project-scoped asset job.
/// Keeps asset-generation packages (e.g. tripo-studio) decoupled from ai-assistant.
struct AssetJobEvent
{
    enum class Kind : uint8_t
    {
        Enqueued,
        Running,
        Completed,
        Failed,
        Cancelled,
    };

    Kind EventKind = Kind::Enqueued;
    std::string JobId;
    std::string OriginTurnId;
    std::string Provider;
    std::string TargetSlot;
    std::string CandidateId;
    std::string ContentDigest;
    std::string AssetPath;
    std::string SlotKind;
    std::string Prompt;
    std::string License;
    std::string Error;
    std::filesystem::path ProjectRoot;
    std::string AssetGuid;
};

// Editor-installed scene/asset services for package modules — deliberately
// the same installed-service shape as EditorPanelRegistry::SetPanelOpener:
// the editor installs handlers at startup; module calls before install are
// loud no-ops. Unlike the other registries this one is called from module
// WORKER threads (asset registration runs on an importer's worker), so the
// handlers are handed out under a lock and invoked unlocked.
class EditorSceneCommands
{
public:
    static EditorSceneCommands& Get();

    using OpenSceneHandler = std::function<void(const std::filesystem::path&)>;
    // Registers freshly imported files with the project's asset registry so
    // path-form references resolve deterministically instead of racing the
    // FileWatcher debounce. Returns how many files FAILED to register.
    using RegisterAssetsHandler = std::function<size_t(const std::vector<std::filesystem::path>&)>;
    using AssetPreviewHandler = std::function<void(const std::filesystem::path&, bool)>;
    using WorldStructureChangedHandler = std::function<void(ECS::World*)>;
    // Capture live entities for CommitAlreadyApplied (Created) or Execute (Deleted).
    // Call only from the editor thread. The caller supplies the complete set of handles.
    enum class EntityChange { Created, Deleted };
    using EntityHistoryFactory = std::function<std::unique_ptr<IEditorCommand>(
        EntityChange, std::string, ECS::World*, EditorChangeNotifications*, std::vector<ECS::EntityHandle>)>;
    using SelectEntityHandler = std::function<void(ECS::EntityHandle)>;
    using ApplyComponentPatchHandler = std::function<bool(
        std::string_view entityId, std::string_view componentName,
        const std::string& patchJson, std::string& outError)>;
    using AssetJobEventHandler = std::function<void(const AssetJobEvent&)>;

    void SetOpenSceneHandler(OpenSceneHandler handler);
    void SetRegisterAssetsHandler(RegisterAssetsHandler handler);
    void SetAssetPreviewHandler(AssetPreviewHandler handler);
    void SetWorldStructureChangedHandler(WorldStructureChangedHandler handler);
    void SetEntityHistoryFactory(EntityHistoryFactory factory);
    EntityHistoryFactory GetEntityHistoryFactory() const;
    void SetSelectEntityHandler(SelectEntityHandler handler);
    void SetApplyComponentPatchHandler(ApplyComponentPatchHandler handler);
    void SetAssetJobEventHandler(AssetJobEventHandler handler);

    // Open a scene in the editor's scene document flow. Loud no-op without an
    // installed handler.
    void OpenScene(const std::filesystem::path& scenePath) const;

    // Register imported files now; returns the count that failed (all of them
    // when no handler is installed — callers treat unregistered files as
    // "resolves after the next scan", never as fatal).
    size_t RegisterImportedAssets(const std::vector<std::filesystem::path>& files) const;

    // Show or clear an asset in the editor's Asset View panel(s). Loud no-op
    // without an installed handler.
    void SetAssetPreview(const std::filesystem::path& assetPath, bool enabled) const;

    // Notify the editor that entities/components were added or removed in world
    // and mark the open scene dirty.
    void NotifyWorldStructureChanged(ECS::World* world) const;

    // Select an entity in the active Scene View / Hierarchy.
    void SelectEntity(ECS::EntityHandle entity) const;

    // Applies a typed JSON patch onto an entity's component through the editor's
    // undo-aware component write path. Returns false when no handler is installed
    // or when the write is refused (with outError populated).
    bool ApplyComponentPatch(std::string_view entityId, std::string_view componentName,
                             const std::string& patchJson, std::string& outError) const;

    // Publishes a project-level asset job lifecycle event to any installed listener.
    // Safe no-op when no listener is installed.
    void PublishAssetJobEvent(const AssetJobEvent& event) const;

private:
    EditorSceneCommands() = default;

    mutable std::mutex m_Mutex;
    OpenSceneHandler m_OpenScene;
    RegisterAssetsHandler m_RegisterAssets;
    AssetPreviewHandler m_SetAssetPreview;
    WorldStructureChangedHandler m_NotifyWorldStructureChanged;
    EntityHistoryFactory m_EntityHistory;
    SelectEntityHandler m_SelectEntity;
    ApplyComponentPatchHandler m_ApplyComponentPatch;
    AssetJobEventHandler m_AssetJobEvent;
};

} // namespace GameEngine::Editor
