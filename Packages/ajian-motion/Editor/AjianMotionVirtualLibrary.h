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
#include <unordered_set>
#include <vector>

namespace GameEngine::AjianMotion
{

/// Assets panel virtual source exposing all 500 MIT Ajian Motion clips under `ajianmotion://`
/// with procedurally rendered neutral-skeleton pose-trail thumbnails and live 3D Asset View previews.
class AjianMotionVirtualLibrary final : public Editor::IEditorAssetsVirtualLibrary
{
  public:
    static constexpr const char* kLibraryId = "ajian_motion_library";
    static constexpr const char* kScheme = "ajianmotion://";
    static constexpr const char* kPreviewSourceAlias = "ajian_motion_preview";

    AjianMotionVirtualLibrary();
    ~AjianMotionVirtualLibrary() override;

    void Shutdown();

    std::string GetId() const override { return kLibraryId; }
    std::string GetLabel() const override { return "Motion"; }
    std::string GetParentLibraryId() const override { return "preset_library"; }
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
    std::vector<Editor::VirtualLibraryContextAction> GetContextActions(
        std::string_view virtualUri,
        const std::filesystem::path& projectAssetsRoot) override;

  private:
    struct WorkItem
    {
        enum class Kind
        {
            Thumbnail,
            Preview,
        };
        Kind Type = Kind::Thumbnail;
        std::string MotionId;
        int Priority = 0;
        std::uint64_t PreviewSeq = 0;
        std::function<void(const std::filesystem::path&)> OnReady;
    };

    void EnsurePreviewSourceRegistered() const;
    void StartWorkersLocked() const;
    void WorkerLoop(bool isPreviewWorker) const;
    std::filesystem::path ResolveCacheRoot() const;
    std::filesystem::path ResolveThumbPath(std::string_view motionId) const;
    std::filesystem::path ResolvePreviewGlbPath(std::string_view motionId) const;
    bool EnsureBvhDownloaded(const std::string& motionId, std::filesystem::path& outBvhPath) const;

    mutable std::mutex m_Mutex;
    mutable std::condition_variable m_Cv;
    mutable std::deque<WorkItem> m_ThumbQueue;
    mutable std::deque<WorkItem> m_PreviewQueue;
    mutable std::unordered_set<std::string> m_InFlightThumbs;
    mutable std::vector<std::thread> m_ThumbWorkers;
    mutable std::thread m_PreviewWorker;
    mutable std::atomic<std::uint64_t> m_PreviewSeq{0};
    mutable bool m_Stop = false;
};

} // namespace GameEngine::AjianMotion
