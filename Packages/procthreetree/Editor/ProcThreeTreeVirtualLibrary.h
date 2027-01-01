#pragma once

#include "Editor/Registries/EditorAssetsVirtualLibraryRegistry.h"
#include "ProcThreeTreeTypes.h"
#include "Types/Types.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_set>
#include <vector>

namespace GameEngine::Editor
{
class UndoRedoService;
}

namespace GameEngine::ProcThreeTreeEditor
{

/// Assets panel virtual source exposing Preset Library (Matsynth PBR materials +
/// procedural trees/plants/rocks/nature) under `presetlib://`.
class ProcThreeTreeVirtualLibrary final : public Editor::IEditorAssetsVirtualLibrary
{
public:
    static constexpr const char* kLibraryId = "preset_library";
    static constexpr const char* kScheme = "presetlib://";

    ProcThreeTreeVirtualLibrary();
    ~ProcThreeTreeVirtualLibrary() override;

    void Shutdown();

    /// Save a copy of the complete recipe in the current project's preset library.
    static bool SaveVegetationPreset(std::string_view recipe, Editor::UndoRedoService* undo, std::string& error);

    std::string GetId() const override { return kLibraryId; }
    std::string GetLabel() const override { return "Preset Library"; }
    std::string GetScheme() const override { return kScheme; }

    std::vector<Editor::VirtualLibraryFolder> GetFolders() const override;
    std::vector<Editor::VirtualLibraryItem> ListItems(std::string_view folderPath,
                                                      std::string_view searchQuery) const override;
    bool TryGetItem(std::string_view virtualUri, Editor::VirtualLibraryItem& outItem) const override;
    void RequestThumbnailAsync(
        std::string_view virtualUri,
        std::function<void(const std::filesystem::path& thumbPath)> onReady) const override;
    void PrioritizeThumbnail(std::string_view virtualUri,
                             Editor::VirtualThumbnailPriority priority) const override;
    void OnSelectItem(std::string_view virtualUri,
                      std::function<void(const std::filesystem::path& previewPath)> onPreviewReady = {}) override;
    void OnActivateItem(std::string_view virtualUri,
                        const std::filesystem::path& projectAssetsRoot) override;
    UI::Interaction::DragPayload BuildDragPayload(const std::vector<std::string>& virtualUris) override;
    std::vector<Editor::VirtualLibraryContextAction> GetContextActions(
        std::string_view virtualUri,
        const std::filesystem::path& projectAssetsRoot) override;

    void ActivateInEditor(std::string_view virtualUri, const std::filesystem::path& projectAssetsRoot,
                          const EditorContext* context) override;
    std::vector<Editor::VirtualLibraryContextAction> ContextActionsInEditor(
        std::string_view virtualUri, const std::filesystem::path& projectAssetsRoot,
        const EditorContext* context) override;

private:
    struct WorkItem
    {
        enum class Kind
        {
            Thumbnail,
            PreviewMaterial,
            PreviewSpecies,
        };
        Kind Type = Kind::Thumbnail;
        std::string Name;
        std::string Recipe;
        std::string ThumbnailKey;
        int32_t CatalogId = -1;
        uint32_t Size = 512;
        uint64_t Seed = 1;
        uint64_t PreviewSeq = 0;
        int Priority = 0; // matches Editor::VirtualThumbnailPriority
        std::function<void(const std::filesystem::path&)> OnReady;
    };

    void EnsureWorkerStarted() const;
    void EnsurePreviewSourceRegistered() const;
    void EnsureCatalogLoadedLocked() const;
    void EnqueueWork(WorkItem item) const;
    void InsertThumbLocked(WorkItem item) const;
    bool PromoteThumbLocked(int32_t catalogId, const std::string& name, int priority) const;

    mutable std::mutex m_CatalogMutex;
    mutable bool m_CatalogLoaded = false;
    mutable std::vector<ProcThreeTree::CatalogEntry> m_CatalogItems;
    mutable std::unordered_set<std::string> m_MineralNames;

    mutable std::mutex m_Mutex;
    mutable std::condition_variable m_Cv;
    mutable std::deque<WorkItem> m_ThumbQueue;
    mutable std::deque<WorkItem> m_PreviewQueue;
    using ThumbnailCallback = std::function<void(const std::filesystem::path&)>;
    mutable FastHashMap<std::string, std::vector<ThumbnailCallback>> m_ThumbnailCallbacks;
    mutable std::vector<std::thread> m_ThumbWorkers;
    mutable std::thread m_PreviewWorker;
    mutable bool m_Stop = false;
    mutable std::atomic<uint64_t> m_PreviewSeq{0};
};

} // namespace GameEngine::ProcThreeTreeEditor
