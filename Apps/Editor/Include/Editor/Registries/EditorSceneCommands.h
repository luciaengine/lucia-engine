#pragma once

#include "ECS/ECS.h"

#include <filesystem>
#include <functional>
#include <mutex>
#include <vector>

namespace GameEngine::Editor
{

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
    using SelectEntityHandler = std::function<void(ECS::EntityHandle)>;

    void SetOpenSceneHandler(OpenSceneHandler handler);
    void SetRegisterAssetsHandler(RegisterAssetsHandler handler);
    void SetAssetPreviewHandler(AssetPreviewHandler handler);
    void SetWorldStructureChangedHandler(WorldStructureChangedHandler handler);
    void SetSelectEntityHandler(SelectEntityHandler handler);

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

private:
    EditorSceneCommands() = default;

    mutable std::mutex m_Mutex;
    OpenSceneHandler m_OpenScene;
    RegisterAssetsHandler m_RegisterAssets;
    AssetPreviewHandler m_SetAssetPreview;
    WorldStructureChangedHandler m_NotifyWorldStructureChanged;
    SelectEntityHandler m_SelectEntity;
};

} // namespace GameEngine::Editor
