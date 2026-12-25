#pragma once

#include "Editor/Registries/EditorAssetsVirtualLibraryRegistry.h"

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
#include <vector>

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

    std::string GetId() const override { return kLibraryId; }
    std::string GetLabel() const override { return "Preset Library"; }
    std::string GetScheme() const override { return kScheme; }

    std::vector<Editor::VirtualLibraryFolder> GetFolders() const override;
    std::vector<Editor::VirtualLibraryItem> ListItems(std::string_view folderPath,
                                                      std::string_view searchQuery) const override;
    void RequestThumbnailAsync(
        std::string_view virtualUri,
        std::function<void(const std::filesystem::path& thumbPath)> onReady) const override;
    void OnSelectItem(std::string_view virtualUri,
                      std::function<void(const std::filesystem::path& previewPath)> onPreviewReady = {}) override;
    void OnActivateItem(std::string_view virtualUri,
                        const std::filesystem::path& projectAssetsRoot) override;
    UI::Interaction::DragPayload BuildDragPayload(const std::vector<std::string>& virtualUris) override;
    std::vector<Editor::VirtualLibraryContextAction> GetContextActions(
        std::string_view virtualUri,
        const std::filesystem::path& projectAssetsRoot) override;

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
        int32_t CatalogId = -1;
        uint32_t Size = 512;
        uint64_t Seed = 1;
        uint64_t PreviewSeq = 0;
        std::function<void(const std::filesystem::path&)> OnReady;
    };

    void EnsureWorkerStarted() const;
    void EnsurePreviewSourceRegistered() const;
    void EnqueueWork(WorkItem item) const;

    mutable std::mutex m_Mutex;
    mutable std::condition_variable m_Cv;
    mutable std::deque<WorkItem> m_Queue;
    mutable std::thread m_Worker;
    mutable bool m_Stop = false;
    mutable std::atomic<uint64_t> m_PreviewSeq{0};
};

} // namespace GameEngine::ProcThreeTreeEditor
