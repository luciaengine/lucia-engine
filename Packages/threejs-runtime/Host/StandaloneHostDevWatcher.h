#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace GameEngine::ThreeJsRuntime
{

/// Lightweight polling watcher for save-to-reload standalone host development loops.
class StandaloneHostDevWatcher
{
public:
    explicit StandaloneHostDevWatcher(uint64_t debounceMs = 150u);

    void AddWatchRoot(const std::filesystem::path& path);
    void ClearWatchRoots();
    void RefreshBaseline();

    /// Scans watched files and emits changed paths once quiet for `debounceMs`.
    bool Poll(uint64_t nowMs, std::vector<std::filesystem::path>& outChangedPaths);

    size_t TrackedFileCount() const { return m_Timestamps.size(); }

private:
    static bool IsWatchedExtension(const std::filesystem::path& path);
    static bool ShouldSkipDirectory(const std::filesystem::path& dirName);
    void CollectFiles(std::unordered_map<std::string, std::filesystem::file_time_type>& outMap) const;

    uint64_t m_DebounceMs = 150u;
    std::vector<std::filesystem::path> m_Roots;
    std::unordered_map<std::string, std::filesystem::file_time_type> m_Timestamps;
    std::vector<std::filesystem::path> m_PendingChanges;
    uint64_t m_LastChangeMs = 0u;
    bool m_HasPendingChanges = false;
};

} // namespace GameEngine::ThreeJsRuntime
