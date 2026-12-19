#pragma once

// Adapted from SamG-Coder/solstice (MIT License, Copyright (c) 2026 SamG-Coder).
// Progressive HTTP Range request formatting, Content-Range parsing, gap-coalesced batch
// scheduling, bounded LRU chunk cache, file-backed dev transport, and Emscripten fetch transport.

#include "Types/ByteBuffer.h"
#include "Types/Types.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::FileSystem
{

enum class HttpRangeResultStatus : uint8
{
    Complete = 0,
    OutOfRange = 1,
    Cancelled = 2,
    Failed = 3,
};

struct HttpRangeRequest
{
    uint64 Offset = 0;
    uint64 Bytes = 0;
};

struct HttpRangeResponse
{
    HttpRangeResultStatus Status = HttpRangeResultStatus::Failed;
    uint16 HttpStatus = 0;
    uint64 TotalSize = 0;
    ByteBuffer Bytes;
    std::string Error;
};

struct CoalescedHttpRange
{
    uint64 Offset = 0;
    uint64 Bytes = 0;
    std::vector<std::size_t> RequestIndices;
};

class IHttpRangeTransport
{
  public:
    virtual ~IHttpRangeTransport() = default;
    virtual HttpRangeResponse FetchRange(const std::string& url, uint64 offset, uint64 bytes) = 0;
};

/// Formats an HTTP Range header value ("bytes=start-end") for `bytes > 0` (clamped at UINT64_MAX).
std::string FormatHttpRangeHeader(uint64 offset, uint64 bytes);

/// Parses an HTTP Content-Range header ("bytes <start>-<end>/<total|*>"). For "*", `outTotal` is 0.
bool ParseContentRangeHeader(std::string_view header, uint64& outStart, uint64& outEnd, uint64& outTotal);

/// Parses a 416 unsatisfiable Content-Range header ("bytes */<total>").
bool ParseContentRangeUnsatisfiable(std::string_view header, uint64& outTotal);

/// Extracts the Content-Range header value from raw HTTP response headers (\r\n or \n delimited).
bool ParseResponseHeadersForContentRange(std::string_view rawHeaders, std::string& outValue);

/// Coalesces sorted/overlapping/nearby HTTP Range requests within `maxGapBytes` and `maxBatchBytes`.
std::vector<CoalescedHttpRange> CoalesceHttpRanges(std::span<const HttpRangeRequest> requests,
                                                   uint64 maxGapBytes = 16384ull,
                                                   uint64 maxBatchBytes = 524288ull);

/// Progressive HTTP Range reader with gap-coalescing batch reads and a thread-safe LRU cache
/// (plus safe 200 OK full-body slicing and 416 OutOfRange handling).
class ProgressiveHttpRangeReader
{
  public:
    ProgressiveHttpRangeReader(std::string url,
                               std::shared_ptr<IHttpRangeTransport> transport,
                               uint64 cacheBudgetBytes = 16ull * 1024ull * 1024ull,
                               uint64 minFetchBytes = 0ull);

    HttpRangeResponse ReadRange(uint64 offset, uint64 bytes);

    /// Streams from `offset` to EOF using KnownTotalSize (if known) or chunked Range reads.
    HttpRangeResponse ReadToEnd(uint64 offset,
                                uint64 maxBytes = std::numeric_limits<uint64>::max(),
                                uint64 chunkBytes = 524288ull);

    std::vector<HttpRangeResponse> ReadBatch(std::span<const HttpRangeRequest> requests,
                                             uint64 maxGapBytes = 16384ull,
                                             uint64 maxBatchBytes = 524288ull);

    void SetMinFetchBytes(uint64 bytes);
    uint64 MinFetchBytes() const;
    const std::string& Url() const { return m_Url; }

    uint64 CachedBytes() const;
    uint64 TransportFetches() const;
    uint64 CacheHits() const;
    uint64 KnownTotalSize() const;
    void ClearCache();

  private:
    HttpRangeResponse ReadRangeInternal(uint64 offset, uint64 bytes, std::optional<uint64> tailLimit);
    struct CacheEntry
    {
        uint64 Offset = 0;
        ByteBuffer Data;
    };

    bool TryReadFromCacheLocked(uint64 offset, uint64 bytes, ByteBuffer& outBytes);
    void InsertCacheLocked(uint64 offset, std::span<const uint8> bytes);

    std::string m_Url;
    std::shared_ptr<IHttpRangeTransport> m_Transport;
    uint64 m_CacheBudgetBytes = 0;
    uint64 m_MinFetchBytes = 0;

    mutable std::mutex m_Mutex;
    std::vector<CacheEntry> m_Lru;
    uint64 m_CachedBytes = 0;
    uint64 m_TransportFetches = 0;
    uint64 m_CacheHits = 0;
    uint64 m_KnownTotalSize = 0;
};

/// Offline/local transport serving exact HTTP 206 slices from a local binary asset file.
std::shared_ptr<IHttpRangeTransport> CreateFileBackedRangeTransport(const std::filesystem::path& localFile);

/// Offline/local transport serving HTTP 206 slices for URLs under `baseUrl` mapped into `localRoot`.
std::shared_ptr<IHttpRangeTransport> CreateDirectoryBackedRangeTransport(const std::filesystem::path& localRoot,
                                                                         std::string baseUrl);

#if defined(__EMSCRIPTEN__)
/// Browser transport issuing synchronous worker-thread HTTP Range fetches via emscripten_fetch.
std::shared_ptr<IHttpRangeTransport> CreateEmscriptenFetchRangeTransport();
#endif

} // namespace GameEngine::FileSystem
