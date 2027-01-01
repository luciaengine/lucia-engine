#pragma once

#include "Thumbnails/AssetThumbnailHandler.h"
#include "Types/FlatMap.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace JobSystem
{
class JobChannel;
class WorkStealingThreadPool;
}

namespace GameEngine
{

// Generates thumbnails for video files by extracting a representative frame.
// Seeks past black/dark intro frames to find a visually meaningful thumbnail.
// Results are cached as PNGs in the thumbnail cache directory.
// Runs on a dedicated JobChannel capped at kMaxExtractionsInFlight so bulk
// gallery loads never occupy the pool's compute workers.
class VideoThumbnailHandler : public AssetThumbnailHandler
{
public:
    static constexpr size_t kMaxExtractionsInFlight = 2;

    /// Extracts frames on `jobs`, which must outlive this handler.
    explicit VideoThumbnailHandler(JobSystem::WorkStealingThreadPool& jobs);
    ~VideoThumbnailHandler() override;

    void SetCacheRoot(const std::filesystem::path& root) override;
    void ResetForProjectSwitch() override;

    std::string GetOrRequest(const std::filesystem::path& assetPath,
                             int desiredSize,
                             std::function<void(const std::string& relPath)> onReady,
                             bool StaticModelListThumbnail = false) override;

private:
    using ReadyCallback = std::function<void(const std::string& relPath)>;

    // Held behind a shared_ptr so a running channel job finishes safely if
    // the handler is destroyed or switched to another project first.
    struct State
    {
        std::mutex Mutex;
        uint64_t Generation = 0;
        bool Stopping = false;
        FlatMap<std::string, std::vector<ReadyCallback>> InFlight;
    };

    std::filesystem::path MakeCachePathLocked(const std::filesystem::path& assetPath) const;
    static std::string FormatResultPath(const std::filesystem::path& cachePath,
                                        const std::filesystem::path& assetsRoot);
    static bool ExtractAndWriteThumbnail(const std::filesystem::path& sourcePath,
                                         const std::filesystem::path& cachePath);
    static void RunExtraction(const std::shared_ptr<State>& state,
                              const std::filesystem::path& sourcePath,
                              const std::filesystem::path& cachePath,
                              const std::filesystem::path& assetsRoot,
                              const std::string& key,
                              uint64_t generation);

    std::unique_ptr<JobSystem::JobChannel> m_Channel;
    std::filesystem::path m_CacheRoot;
    std::shared_ptr<State> m_State = std::make_shared<State>();
};

} // namespace GameEngine
