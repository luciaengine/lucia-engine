// Adapted from SamG-Coder/solstice (MIT License, Copyright (c) 2026 SamG-Coder).
// Progressive HTTP Range request formatting, Content-Range parsing, gap-coalesced batching,
// bounded LRU caching, local file transport, and Emscripten fetch backend.

#include "FileSystem/HttpRangeReader.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstring>
#include <fstream>
#include <limits>
#include <system_error>

#if defined(__EMSCRIPTEN__)
#include <emscripten/fetch.h>
#endif

namespace GameEngine::FileSystem
{
namespace
{

std::string_view TrimAscii(std::string_view s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())))
        s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))
        s.remove_suffix(1);
    return s;
}

bool StartsWithCaseInsensitive(std::string_view s, std::string_view prefix)
{
    if (s.size() < prefix.size())
        return false;
    for (std::size_t i = 0; i < prefix.size(); ++i)
    {
        if (std::tolower(static_cast<unsigned char>(s[i])) !=
            std::tolower(static_cast<unsigned char>(prefix[i])))
            return false;
    }
    return true;
}

bool ParseU64Strict(std::string_view s, uint64& out)
{
    if (s.empty())
        return false;
    uint64 v = 0;
    const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v, 10);
    if (ec != std::errc{} || ptr != s.data() + s.size())
        return false;
    out = v;
    return true;
}

uint64 AddSaturating(uint64 a, uint64 b)
{
    constexpr uint64 kMax = std::numeric_limits<uint64>::max();
    return a > kMax - b ? kMax : (a + b);
}

HttpRangeResponse SliceFromBuffer(std::span<const uint8> chunk, uint64 chunkOffset,
                                  uint64 reqOffset, uint64 reqBytes, uint64 totalSize, uint16 httpStatus)
{
    HttpRangeResponse resp{};
    resp.HttpStatus = httpStatus;
    resp.TotalSize = totalSize;

    const uint64 chunkEnd = AddSaturating(chunkOffset, chunk.size());
    if (reqOffset < chunkOffset || reqOffset >= chunkEnd)
    {
        resp.Status = HttpRangeResultStatus::OutOfRange;
        resp.HttpStatus = 416;
        resp.Error = "Requested range lies outside fetched response buffer";
        return resp;
    }

    const uint64 rel = reqOffset - chunkOffset;
    const uint64 avail = chunk.size() - rel;
    const uint64 copyBytes = std::min(reqBytes, avail);
    resp.Bytes = ByteBuffer::CopyOf(chunk.subspan(static_cast<std::size_t>(rel),
                                                  static_cast<std::size_t>(copyBytes)));
    resp.Status = HttpRangeResultStatus::Complete;
    return resp;
}

class FileBackedRangeTransport final : public IHttpRangeTransport
{
  public:
    explicit FileBackedRangeTransport(std::filesystem::path file)
        : m_File(std::move(file))
    {
    }

    HttpRangeResponse FetchRange(const std::string& /*url*/, uint64 offset, uint64 bytes) override
    {
        HttpRangeResponse resp{};
        std::error_code ec;
        const uint64 fileSize = std::filesystem::file_size(m_File, ec);
        if (ec)
        {
            resp.Status = HttpRangeResultStatus::Failed;
            resp.HttpStatus = 404;
            resp.Error = ec.message();
            return resp;
        }
        resp.TotalSize = fileSize;
        if (bytes == 0)
        {
            resp.Status = HttpRangeResultStatus::Complete;
            resp.HttpStatus = 206;
            return resp;
        }
        if (offset >= fileSize)
        {
            resp.Status = HttpRangeResultStatus::OutOfRange;
            resp.HttpStatus = 416;
            resp.Error = "Offset past EOF";
            return resp;
        }

        std::ifstream in(m_File, std::ios::binary);
        if (!in)
        {
            resp.Status = HttpRangeResultStatus::Failed;
            resp.HttpStatus = 500;
            resp.Error = "Failed to open backing file";
            return resp;
        }

        const uint64 count = std::min(bytes, fileSize - offset);
        ByteBuffer buf(static_cast<std::size_t>(count));
        in.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
        in.read(reinterpret_cast<char*>(buf.Data()), static_cast<std::streamsize>(count));
        const auto got = static_cast<uint64>(in.gcount());
        if (got == 0 && count > 0)
        {
            resp.Status = HttpRangeResultStatus::Failed;
            resp.HttpStatus = 500;
            resp.Error = "Read returned 0 bytes";
            return resp;
        }
        buf.Truncate(static_cast<std::size_t>(got));
        resp.Status = HttpRangeResultStatus::Complete;
        resp.HttpStatus = 206;
        resp.Bytes = std::move(buf);
        return resp;
    }

  private:
    std::filesystem::path m_File;
};

#if defined(__EMSCRIPTEN__)
class EmscriptenFetchRangeTransport final : public IHttpRangeTransport
{
  public:
    HttpRangeResponse FetchRange(const std::string& url, uint64 offset, uint64 bytes) override
    {
        HttpRangeResponse resp{};
        if (bytes == 0)
        {
            resp.Status = HttpRangeResultStatus::Complete;
            resp.HttpStatus = 206;
            return resp;
        }

        const std::string rangeHeader = FormatHttpRangeHeader(offset, bytes);
        const char* headers[] = {"Range", rangeHeader.c_str(), nullptr};

        emscripten_fetch_attr_t attr{};
        emscripten_fetch_attr_init(&attr);
        std::strcpy(attr.requestMethod, "GET");
        attr.requestHeaders = headers;
        attr.attributes = EMSCRIPTEN_FETCH_LOAD_TO_MEMORY | EMSCRIPTEN_FETCH_SYNCHRONOUS;

        emscripten_fetch_t* fetch = emscripten_fetch(&attr, url.c_str());
        if (!fetch)
        {
            resp.Status = HttpRangeResultStatus::Failed;
            resp.Error = "emscripten_fetch returned null";
            return resp;
        }

        resp.HttpStatus = static_cast<uint16>(fetch->status);
        if (fetch->status == 416)
        {
            resp.Status = HttpRangeResultStatus::OutOfRange;
            resp.Error = "HTTP 416 Range Not Satisfiable";
        }
        else if (fetch->status >= 200 && fetch->status < 300 && fetch->data && fetch->numBytes > 0)
        {
            const auto* raw = reinterpret_cast<const uint8*>(fetch->data);
            resp.Bytes = ByteBuffer::CopyOf(std::span<const uint8>(raw, static_cast<std::size_t>(fetch->numBytes)));
            resp.Status = HttpRangeResultStatus::Complete;
            if (fetch->status == 200)
                resp.TotalSize = static_cast<uint64>(fetch->numBytes);
        }
        else
        {
            resp.Status = HttpRangeResultStatus::Failed;
            resp.Error = "HTTP fetch failed with status " + std::to_string(fetch->status);
        }
        emscripten_fetch_close(fetch);
        return resp;
    }
};
#endif

} // namespace

std::string FormatHttpRangeHeader(uint64 offset, uint64 bytes)
{
    if (bytes == 0)
        return "bytes=" + std::to_string(offset) + "-" + std::to_string(offset);
    const uint64 end = AddSaturating(offset, bytes - 1ull);
    return "bytes=" + std::to_string(offset) + "-" + std::to_string(end);
}

bool ParseContentRangeHeader(std::string_view header, uint64& outStart, uint64& outEnd, uint64& outTotal)
{
    header = TrimAscii(header);
    if (!StartsWithCaseInsensitive(header, "bytes "))
        return false;
    header = TrimAscii(header.substr(6));

    const std::size_t dash = header.find('-');
    const std::size_t slash = header.find('/');
    if (dash == std::string_view::npos || slash == std::string_view::npos || slash < dash)
        return false;

    uint64 start = 0;
    uint64 end = 0;
    if (!ParseU64Strict(TrimAscii(header.substr(0, dash)), start) ||
        !ParseU64Strict(TrimAscii(header.substr(dash + 1, slash - dash - 1)), end))
        return false;
    if (start > end)
        return false;

    const std::string_view totalPart = TrimAscii(header.substr(slash + 1));
    uint64 total = 0;
    if (totalPart == "*")
    {
        total = 0;
    }
    else
    {
        if (!ParseU64Strict(totalPart, total))
            return false;
        if (end >= total)
            return false;
    }

    outStart = start;
    outEnd = end;
    outTotal = total;
    return true;
}

bool ParseContentRangeUnsatisfiable(std::string_view header, uint64& outTotal)
{
    header = TrimAscii(header);
    if (!StartsWithCaseInsensitive(header, "bytes "))
        return false;
    header = TrimAscii(header.substr(6));
    if (!header.starts_with("*/"))
        return false;
    return ParseU64Strict(TrimAscii(header.substr(2)), outTotal);
}

std::vector<CoalescedHttpRange> CoalesceHttpRanges(std::span<const HttpRangeRequest> requests,
                                                   uint64 maxGapBytes,
                                                   uint64 maxBatchBytes)
{
    std::vector<std::size_t> order;
    order.reserve(requests.size());
    for (std::size_t i = 0; i < requests.size(); ++i)
    {
        if (requests[i].Bytes > 0)
            order.push_back(i);
    }
    if (order.empty())
        return {};

    std::sort(order.begin(), order.end(),
              [&requests](std::size_t a, std::size_t b)
              {
                  if (requests[a].Offset != requests[b].Offset)
                      return requests[a].Offset < requests[b].Offset;
                  return requests[a].Bytes < requests[b].Bytes;
              });

    const uint64 effectiveMaxBatch = std::max<uint64>(maxBatchBytes, 1ull);
    std::vector<CoalescedHttpRange> out;
    CoalescedHttpRange current{};
    current.Offset = requests[order[0]].Offset;
    current.Bytes = requests[order[0]].Bytes;
    current.RequestIndices.push_back(order[0]);

    for (std::size_t k = 1; k < order.size(); ++k)
    {
        const std::size_t idx = order[k];
        const HttpRangeRequest& r = requests[idx];
        const uint64 curEnd = AddSaturating(current.Offset, current.Bytes);
        const uint64 reqEnd = AddSaturating(r.Offset, r.Bytes);

        const bool withinGap = (r.Offset <= curEnd) || ((r.Offset - curEnd) <= maxGapBytes);
        const uint64 newEnd = std::max(curEnd, reqEnd);
        const uint64 newSpan = newEnd - current.Offset;

        if (withinGap && newSpan <= effectiveMaxBatch)
        {
            current.Bytes = newSpan;
            current.RequestIndices.push_back(idx);
        }
        else
        {
            out.push_back(std::move(current));
            current = {};
            current.Offset = r.Offset;
            current.Bytes = r.Bytes;
            current.RequestIndices.push_back(idx);
        }
    }
    out.push_back(std::move(current));
    return out;
}

ProgressiveHttpRangeReader::ProgressiveHttpRangeReader(std::string url,
                                                       std::shared_ptr<IHttpRangeTransport> transport,
                                                       uint64 cacheBudgetBytes)
    : m_Url(std::move(url))
    , m_Transport(std::move(transport))
    , m_CacheBudgetBytes(cacheBudgetBytes)
{
}

bool ProgressiveHttpRangeReader::TryReadFromCacheLocked(uint64 offset, uint64 bytes, ByteBuffer& outBytes)
{
    const uint64 reqEnd = AddSaturating(offset, bytes);
    for (auto it = m_Lru.begin(); it != m_Lru.end(); ++it)
    {
        const uint64 entryEnd = AddSaturating(it->Offset, it->Data.Size());
        if (it->Offset <= offset && reqEnd <= entryEnd)
        {
            const uint64 rel = offset - it->Offset;
            outBytes = ByteBuffer::CopyOf(std::span<const uint8>(
                it->Data.Data() + rel, static_cast<std::size_t>(bytes)));
            if (it != m_Lru.begin())
                m_Lru.splice(m_Lru.begin(), m_Lru, it);
            ++m_CacheHits;
            return true;
        }
    }
    return false;
}

void ProgressiveHttpRangeReader::InsertCacheLocked(uint64 offset, std::span<const uint8> bytes)
{
    if (m_CacheBudgetBytes == 0 || bytes.empty() || bytes.size() > m_CacheBudgetBytes)
        return;

    while (!m_Lru.empty() && m_CachedBytes + bytes.size() > m_CacheBudgetBytes)
    {
        m_CachedBytes -= m_Lru.back().Data.Size();
        m_Lru.pop_back();
    }

    CacheEntry entry{};
    entry.Offset = offset;
    entry.Data = ByteBuffer::CopyOf(bytes);
    m_CachedBytes += entry.Data.Size();
    m_Lru.push_front(std::move(entry));
}

HttpRangeResponse ProgressiveHttpRangeReader::ReadRange(uint64 offset, uint64 bytes)
{
    if (bytes == 0)
        return HttpRangeResponse{HttpRangeResultStatus::Complete, 206, KnownTotalSize(), ByteBuffer{}, {}};

    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        ByteBuffer cached;
        if (TryReadFromCacheLocked(offset, bytes, cached))
            return HttpRangeResponse{HttpRangeResultStatus::Complete, 206, m_KnownTotalSize, std::move(cached), {}};
    }

    if (!m_Transport)
        return HttpRangeResponse{HttpRangeResultStatus::Failed, 0, 0, ByteBuffer{}, "No HTTP range transport configured"};

    HttpRangeResponse fetched = m_Transport->FetchRange(m_Url, offset, bytes);
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        ++m_TransportFetches;
        if (fetched.TotalSize > 0)
            m_KnownTotalSize = fetched.TotalSize;
    }

    if (fetched.Status != HttpRangeResultStatus::Complete)
        return fetched;

    if (fetched.HttpStatus == 200)
    {
        const uint64 total = fetched.Bytes.Size();
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_KnownTotalSize = total;
            InsertCacheLocked(0ull, std::span<const uint8>(fetched.Bytes.Data(), fetched.Bytes.Size()));
        }
        return SliceFromBuffer(std::span<const uint8>(fetched.Bytes.Data(), fetched.Bytes.Size()),
                               0ull, offset, bytes, total, 200);
    }

    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        InsertCacheLocked(offset, std::span<const uint8>(fetched.Bytes.Data(), fetched.Bytes.Size()));
    }
    return fetched;
}

std::vector<HttpRangeResponse> ProgressiveHttpRangeReader::ReadBatch(std::span<const HttpRangeRequest> requests,
                                                                     uint64 maxGapBytes,
                                                                     uint64 maxBatchBytes)
{
    std::vector<HttpRangeResponse> results(requests.size());
    std::vector<std::size_t> missOriginalIndices;
    std::vector<HttpRangeRequest> missRequests;
    missOriginalIndices.reserve(requests.size());
    missRequests.reserve(requests.size());

    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        for (std::size_t i = 0; i < requests.size(); ++i)
        {
            const HttpRangeRequest& req = requests[i];
            if (req.Bytes == 0)
            {
                results[i] = HttpRangeResponse{HttpRangeResultStatus::Complete, 206, m_KnownTotalSize, ByteBuffer{}, {}};
                continue;
            }
            ByteBuffer cached;
            if (TryReadFromCacheLocked(req.Offset, req.Bytes, cached))
            {
                results[i] = HttpRangeResponse{HttpRangeResultStatus::Complete, 206, m_KnownTotalSize,
                                               std::move(cached), {}};
            }
            else
            {
                missOriginalIndices.push_back(i);
                missRequests.push_back(req);
            }
        }
    }

    if (missRequests.empty())
        return results;

    if (!m_Transport)
    {
        for (std::size_t idx : missOriginalIndices)
            results[idx] = HttpRangeResponse{HttpRangeResultStatus::Failed, 0, 0, ByteBuffer{}, "No HTTP range transport configured"};
        return results;
    }

    const std::vector<CoalescedHttpRange> batches =
        CoalesceHttpRanges(missRequests, maxGapBytes, maxBatchBytes);

    for (const CoalescedHttpRange& batch : batches)
    {
        HttpRangeResponse fetched = m_Transport->FetchRange(m_Url, batch.Offset, batch.Bytes);
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            ++m_TransportFetches;
            if (fetched.TotalSize > 0)
                m_KnownTotalSize = fetched.TotalSize;
        }

        if (fetched.Status != HttpRangeResultStatus::Complete)
        {
            for (std::size_t missIdx : batch.RequestIndices)
            {
                const std::size_t origIdx = missOriginalIndices[missIdx];
                results[origIdx].Status = fetched.Status;
                results[origIdx].HttpStatus = fetched.HttpStatus;
                results[origIdx].TotalSize = fetched.TotalSize;
                results[origIdx].Error = fetched.Error;
            }
            continue;
        }

        const uint64 chunkBase = (fetched.HttpStatus == 200) ? 0ull : batch.Offset;
        const uint64 total = (fetched.HttpStatus == 200) ? fetched.Bytes.Size() : fetched.TotalSize;
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            if (total > 0)
                m_KnownTotalSize = total;
            InsertCacheLocked(chunkBase, std::span<const uint8>(fetched.Bytes.Data(), fetched.Bytes.Size()));
        }

        const std::span<const uint8> span(fetched.Bytes.Data(), fetched.Bytes.Size());
        for (std::size_t missIdx : batch.RequestIndices)
        {
            const std::size_t origIdx = missOriginalIndices[missIdx];
            const HttpRangeRequest& req = requests[origIdx];
            results[origIdx] = SliceFromBuffer(span, chunkBase, req.Offset, req.Bytes, total, fetched.HttpStatus);
        }
    }

    return results;
}

uint64 ProgressiveHttpRangeReader::CachedBytes() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_CachedBytes;
}

uint64 ProgressiveHttpRangeReader::TransportFetches() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_TransportFetches;
}

uint64 ProgressiveHttpRangeReader::CacheHits() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_CacheHits;
}

uint64 ProgressiveHttpRangeReader::KnownTotalSize() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_KnownTotalSize;
}

void ProgressiveHttpRangeReader::ClearCache()
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_Lru.clear();
    m_CachedBytes = 0;
}

std::shared_ptr<IHttpRangeTransport> CreateFileBackedRangeTransport(const std::filesystem::path& localFile)
{
    return std::make_shared<FileBackedRangeTransport>(localFile);
}

#if defined(__EMSCRIPTEN__)
std::shared_ptr<IHttpRangeTransport> CreateEmscriptenFetchRangeTransport()
{
    return std::make_shared<EmscriptenFetchRangeTransport>();
}
#endif

} // namespace GameEngine::FileSystem
