#pragma once

#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace GameEngine::AssetCore
{

/// Content-addressed persistent disk cache with epoch-wide invalidation on base
/// fingerprint change, checksum verification, atomic writes, and session-protected
/// LRU eviction (entries touched in the current session are never evicted).
class SessionDiskCache
{
public:
    using BuilderFn = std::function<bool(std::vector<uint8>& outBytes)>;

    static SessionDiskCache Open(
        const std::filesystem::path& cacheDir,
        uint64 baseFingerprint,
        uint64 maxBytes);

    /// Fetch a cached entry matching @p inputFingerprint or build and persist it atomically.
    bool FetchOrBuild(
        std::string_view keyName,
        uint64 inputFingerprint,
        const BuilderFn& builder,
        std::vector<uint8>& outBytes,
        bool* outCacheHit = nullptr);

    uint64 EntryCount() const;
    uint64 TotalBytes() const;
    uint64 BaseFingerprint() const noexcept { return m_BaseFingerprint; }

private:
    struct EntryMeta
    {
        uint64 SizeBytes = 0u;
        uint64 LastAccessOrder = 0u;
        bool TouchedThisSession = false;
    };

    SessionDiskCache(std::filesystem::path cacheDir, uint64 baseFingerprint, uint64 maxBytes);

    std::filesystem::path PathForKeyLocked(std::string_view keyName) const;
    void ScanExistingEntriesLocked();
    void EvictColdEntriesLocked();
    bool WriteEntryAtomicLocked(const std::filesystem::path& path, uint64 inputFingerprint, std::span<const uint8> bytes);
    bool ReadEntryLocked(const std::filesystem::path& path, uint64 expectedInputFingerprint, std::vector<uint8>& outBytes);

    mutable std::mutex m_Mutex;
    std::filesystem::path m_CacheDir;
    uint64 m_BaseFingerprint = 0u;
    uint64 m_MaxBytes = 0u;
    uint64 m_AccessCounter = 1u;
    uint64 m_TotalBytes = 0u;
    FlatMap<std::string, EntryMeta> m_Entries;
};

/// Controls deterministic synchronous execution of background work during
/// headless verification runs (controlled by GE_STEADY_VERIFY or test override).
class SteadyVerifyGate
{
public:
    static bool IsSteadyVerifyEnabled() noexcept;
    static void SetOverrideForTesting(std::optional<bool> enabled) noexcept;

    template <typename TaskFn, typename AsyncDispatchFn>
    static void Dispatch(TaskFn&& task, AsyncDispatchFn&& asyncDispatch)
    {
        if (IsSteadyVerifyEnabled())
        {
            std::forward<TaskFn>(task)();
        }
        else
        {
            std::forward<AsyncDispatchFn>(asyncDispatch)(std::forward<TaskFn>(task));
        }
    }
};

} // namespace GameEngine::AssetCore
