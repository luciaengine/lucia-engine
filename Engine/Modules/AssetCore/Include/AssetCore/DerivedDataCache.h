#pragma once

#include "Types/Types.h"

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace GameEngine::AssetCore
{

/// Outcome status for DerivedDataCache and remote-store operations.
enum class DerivedDataStatus : std::uint8_t
{
    Ok = 0,
    NotFound,
    InvalidKey,
    Corrupted,
    IoError,
    RemoteError,
    SkippedOversize,
};

/// Stable human-readable label for a DerivedDataStatus value.
const char* ToString(DerivedDataStatus status) noexcept;

/// Content-addressed key combining a single-segment namespace with both FNV-1a-64 and SHA-256 digests.
struct DerivedDataKey
{
    std::string Namespace;
    std::uint64_t FnvHash = 0u;
    std::array<std::uint8_t, 32> Sha256Hash{};

    /// Builds a key by hashing `content` under `ns` with FNV-1a-64 and SHA-256.
    static DerivedDataKey FromBytes(std::string_view ns, std::span<const std::uint8_t> content);

    /// Builds a key by length-prefixing and hashing each text part in order under `ns`.
    static DerivedDataKey FromParts(std::string_view ns, std::span<const std::string_view> parts);

    /// True when `Namespace` is a safe single path segment (no separators, traversal, or control chars).
    bool IsValid() const noexcept;

    /// Returns the 64-character lowercase hexadecimal SHA-256 digest.
    std::string HexDigest() const;

    /// Returns the 16-character lowercase hexadecimal FNV-1a-64 digest.
    std::string FnvHex() const;

    /// Returns `<namespace>:<fnv16hex>:<sha256hex>`.
    std::string CanonicalKey() const;

    bool operator==(const DerivedDataKey&) const = default;
};

/// Point-in-time snapshot of DerivedDataCache hit, miss, upload, and eviction metrics.
struct DerivedDataMetrics
{
    std::uint64_t LocalHits = 0u;
    std::uint64_t LocalMisses = 0u;
    std::uint64_t RemoteHits = 0u;
    std::uint64_t RemoteMisses = 0u;
    std::uint64_t RemoteErrors = 0u;
    std::uint64_t LocalWrites = 0u;
    std::uint64_t LocalWriteErrors = 0u;
    std::uint64_t RemoteUploads = 0u;
    std::uint64_t RemoteUploadErrors = 0u;
    std::uint64_t CorruptEntriesPurged = 0u;
    std::uint64_t Evictions = 0u;
    std::uint64_t BytesReadLocal = 0u;
    std::uint64_t BytesReadRemote = 0u;
    std::uint64_t BytesWrittenLocal = 0u;
    std::uint64_t BytesUploadedRemote = 0u;
    std::uint64_t BytesEvicted = 0u;
    std::uint64_t CurrentLocalBytes = 0u;
    std::uint64_t CurrentLocalEntryCount = 0u;
};

/// Result returned by DerivedDataCache::Get().
struct DerivedDataGetResult
{
    DerivedDataStatus Status = DerivedDataStatus::NotFound;
    std::vector<std::uint8_t> Data;
    bool FromRemote = false;

    explicit operator bool() const noexcept { return Status == DerivedDataStatus::Ok; }
};

/// Pluggable remote cache tier backend (shared network directory, HTTP cache service, etc.).
/// Implementations must be safe to call concurrently from JobSystem worker threads.
class IDerivedDataRemoteStore
{
  public:
    virtual ~IDerivedDataRemoteStore() = default;

    /// Checks whether `key` exists in the remote tier (`Ok` when present, `NotFound` when absent).
    virtual DerivedDataStatus Exists(const DerivedDataKey& key) const = 0;

    /// Downloads bytes for `key` into `outBytes`.
    virtual DerivedDataStatus Fetch(const DerivedDataKey& key, std::vector<std::uint8_t>& outBytes) const = 0;

    /// Uploads `bytes` under `key`.
    virtual DerivedDataStatus Store(const DerivedDataKey& key, std::span<const std::uint8_t> bytes) = 0;

    /// Short diagnostic name for this backend.
    virtual const char* GetName() const noexcept = 0;
};

/// Shared-directory remote cache backend using integrity envelopes and atomic temp-file writes.
class FileShareDerivedDataStore final : public IDerivedDataRemoteStore
{
  public:
    explicit FileShareDerivedDataStore(std::filesystem::path rootDirectory);

    DerivedDataStatus Exists(const DerivedDataKey& key) const override;
    DerivedDataStatus Fetch(const DerivedDataKey& key, std::vector<std::uint8_t>& outBytes) const override;
    DerivedDataStatus Store(const DerivedDataKey& key, std::span<const std::uint8_t> bytes) override;
    const char* GetName() const noexcept override { return "FileShare"; }

    const std::filesystem::path& GetRootDirectory() const noexcept { return m_RootDirectory; }

  private:
    std::filesystem::path m_RootDirectory;
};

/// HTTP request descriptor passed to an HttpDerivedDataRemoteStore transport callback.
struct HttpDerivedDataRequest
{
    std::string Method;
    std::string Url;
    std::vector<std::pair<std::string, std::string>> Headers;
    std::vector<std::uint8_t> Body;
};

/// HTTP response descriptor returned by an HttpDerivedDataRemoteStore transport callback.
struct HttpDerivedDataResponse
{
    int StatusCode = 0;
    std::vector<std::uint8_t> Body;
    std::string Error;
};

/// Abstract HTTP transport callback so HttpDerivedDataRemoteStore stays free of external HTTP dependencies.
using HttpDerivedDataTransportFn = std::function<HttpDerivedDataResponse(const HttpDerivedDataRequest&)>;

/// HTTP-protocol remote cache adapter using `HEAD`/`GET`/`PUT` over `<baseUrl>/v1/ddc/<namespace>/<fnv>-<sha256>`.
class HttpDerivedDataRemoteStore final : public IDerivedDataRemoteStore
{
  public:
    HttpDerivedDataRemoteStore(std::string baseUrl,
                               HttpDerivedDataTransportFn transport,
                               std::string bearerToken = {});

    DerivedDataStatus Exists(const DerivedDataKey& key) const override;
    DerivedDataStatus Fetch(const DerivedDataKey& key, std::vector<std::uint8_t>& outBytes) const override;
    DerivedDataStatus Store(const DerivedDataKey& key, std::span<const std::uint8_t> bytes) override;
    const char* GetName() const noexcept override { return "Http"; }

    /// Builds the canonical REST URL for `key`.
    std::string BuildEntryUrl(const DerivedDataKey& key) const;

  private:
    std::vector<std::pair<std::string, std::string>> BuildCommonHeaders(const DerivedDataKey& key) const;

    std::string m_BaseUrl;
    HttpDerivedDataTransportFn m_Transport;
    std::string m_BearerToken;
};

/// Configuration for DerivedDataCache local disk storage and remote tier policy.
struct DerivedDataCacheConfig
{
    std::filesystem::path LocalRoot;
    /// Maximum local disk footprint in bytes; 0 disables LRU eviction.
    std::uint64_t MaxLocalBytes = 512ull * 1024ull * 1024ull;
    bool ReadFromRemote = true;
    bool WriteThroughToRemote = true;
    bool PopulateLocalOnRemoteHit = true;
    bool VerifyIntegrityOnRead = true;
};

/// Task scheduling callback used for async cache operations (typically wraps JobSystem::WorkStealingThreadPool).
using DerivedDataTaskDispatcher = std::function<void(std::function<void()>)>;

/// Waitable completion handle for an asynchronous DerivedDataCache operation.
template <typename T>
class DerivedDataAsyncOp
{
  public:
    bool IsDone() const noexcept { return m_Done.load(std::memory_order_acquire); }

    void Wait() const
    {
        std::unique_lock<std::mutex> lock(m_Mutex);
        m_Cv.wait(lock, [this] { return m_Done.load(std::memory_order_acquire); });
    }

    const T& GetResult() const
    {
        Wait();
        return m_Result;
    }

    void Complete(T result)
    {
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_Result = std::move(result);
            m_Done.store(true, std::memory_order_release);
        }
        m_Cv.notify_all();
    }

  private:
    mutable std::mutex m_Mutex;
    mutable std::condition_variable m_Cv;
    std::atomic<bool> m_Done{false};
    T m_Result{};
};

/**
 * @brief Content-addressed local-disk Derived Data Cache with atomic writes, LRU eviction,
 * pluggable remote tier fallback/write-through, metrics, and JobSystem-safe async entry points.
 *
 * Thread affinity: every method is thread-safe. Remote I/O runs outside the local index mutex so
 * concurrent workers do not stall local cache hits.
 */
class DerivedDataCache
{
  public:
    explicit DerivedDataCache(DerivedDataCacheConfig config,
                              std::shared_ptr<IDerivedDataRemoteStore> remoteStore = nullptr);

    /// Replaces or clears the attached remote store tier.
    void SetRemoteStore(std::shared_ptr<IDerivedDataRemoteStore> remoteStore);

    /// Checks whether `key` is currently cached locally (does not query remote).
    bool ContainsLocal(const DerivedDataKey& key) const;

    /// Fetches `key` from local disk, falling back to the remote store when enabled.
    DerivedDataGetResult Get(const DerivedDataKey& key);

    /// Stores `bytes` under `key` locally (enforcing LRU size limits) and optionally uploads to remote.
    DerivedDataStatus Put(const DerivedDataKey& key, std::span<const std::uint8_t> bytes);

    /// Removes `key` from the local disk cache only. Returns true if an entry existed locally.
    bool RemoveLocal(const DerivedDataKey& key);

    /// Evicts least-recently-used local entries until the cache footprint is at or below `maxBytes`.
    std::uint64_t EvictToLimit(std::uint64_t maxBytes);

    /// Removes every entry from the local disk cache.
    void ClearLocal();

    /// Dispatches Get() through `dispatcher` (or runs inline when `dispatcher` is empty).
    std::shared_ptr<DerivedDataAsyncOp<DerivedDataGetResult>> GetAsync(
        DerivedDataKey key,
        const DerivedDataTaskDispatcher& dispatcher = {});

    /// Dispatches Put() through `dispatcher` (or runs inline when `dispatcher` is empty).
    std::shared_ptr<DerivedDataAsyncOp<DerivedDataStatus>> PutAsync(
        DerivedDataKey key,
        std::vector<std::uint8_t> bytes,
        const DerivedDataTaskDispatcher& dispatcher = {});

    /// Returns a consistent snapshot of cache counters and current local footprint.
    DerivedDataMetrics GetMetrics() const noexcept;

    /// Resets cumulative hit/miss/upload/eviction counters while keeping current footprint stats accurate.
    void ResetCounters() noexcept;

    const DerivedDataCacheConfig& GetConfig() const noexcept { return m_Config; }

  private:
    struct LruEntry
    {
        std::string CanonicalKey;
        std::filesystem::path FilePath;
        std::uint64_t SizeBytes = 0u;
    };

    void ScanExistingLocalEntries();
    std::shared_ptr<IDerivedDataRemoteStore> GetRemoteStoreSnapshot() const;
    DerivedDataStatus WriteLocalEntry(const DerivedDataKey& key, std::span<const std::uint8_t> bytes);
    std::uint64_t EvictLocked(std::uint64_t maxBytes);
    void EraseEntryLocked(const std::string& canonicalKey, bool countAsEviction);
    void RefreshMetricsFootprintLocked() noexcept;

    DerivedDataCacheConfig m_Config;

    mutable std::mutex m_RemoteMutex;
    std::shared_ptr<IDerivedDataRemoteStore> m_RemoteStore;

    mutable std::mutex m_IndexMutex;
    std::list<LruEntry> m_LruList; // Front = most recently used, Back = least recently used.
    FastHashMap<std::string, std::list<LruEntry>::iterator> m_Index;
    std::uint64_t m_TotalLocalBytes = 0u;

    std::atomic<std::uint64_t> m_LocalHits{0u};
    std::atomic<std::uint64_t> m_LocalMisses{0u};
    std::atomic<std::uint64_t> m_RemoteHits{0u};
    std::atomic<std::uint64_t> m_RemoteMisses{0u};
    std::atomic<std::uint64_t> m_RemoteErrors{0u};
    std::atomic<std::uint64_t> m_LocalWrites{0u};
    std::atomic<std::uint64_t> m_LocalWriteErrors{0u};
    std::atomic<std::uint64_t> m_RemoteUploads{0u};
    std::atomic<std::uint64_t> m_RemoteUploadErrors{0u};
    std::atomic<std::uint64_t> m_CorruptEntriesPurged{0u};
    std::atomic<std::uint64_t> m_Evictions{0u};
    std::atomic<std::uint64_t> m_BytesReadLocal{0u};
    std::atomic<std::uint64_t> m_BytesReadRemote{0u};
    std::atomic<std::uint64_t> m_BytesWrittenLocal{0u};
    std::atomic<std::uint64_t> m_BytesUploadedRemote{0u};
    std::atomic<std::uint64_t> m_BytesEvicted{0u};
    std::atomic<std::uint64_t> m_CurrentLocalBytes{0u};
    std::atomic<std::uint64_t> m_CurrentLocalEntryCount{0u};
};

} // namespace GameEngine::AssetCore
