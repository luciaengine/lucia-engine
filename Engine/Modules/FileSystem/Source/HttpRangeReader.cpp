// Adapted from SamG-Coder/solstice (MIT License, Copyright (c) 2026 SamG-Coder).
// Progressive HTTP Range request formatting, Content-Range parsing, gap-coalesced batching,
// bounded LRU caching, local file transport, and Emscripten fetch backend.

#include "FileSystem/HttpRangeReader.h"
#include "Types/ParseNumber.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"

#include <algorithm>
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

uint64 AddSaturating(uint64 a, uint64 b)
{
    constexpr uint64 kMax = std::numeric_limits<uint64>::max();
    return a > kMax - b ? kMax : (a + b);
}

int HexNibble(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F')
        return 10 + (c - 'A');
    return -1;
}

bool PercentDecode(std::string_view input, std::string& out)
{
    out.clear();
    out.reserve(input.size());
    for (std::size_t i = 0; i < input.size(); ++i)
    {
        if (input[i] == '%')
        {
            if (i + 2 >= input.size())
                return false;
            const int hi = HexNibble(input[i + 1]);
            const int lo = HexNibble(input[i + 2]);
            if (hi < 0 || lo < 0)
                return false;
            out.push_back(static_cast<char>((hi << 4) | lo));
            i += 2;
        }
        else
        {
            out.push_back(input[i]);
        }
    }
    return true;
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

HttpRangeResponse ReadLocalFileRange(const std::filesystem::path& file, uint64 offset, uint64 bytes)
{
    HttpRangeResponse resp{};
    std::error_code ec;
    const uint64 fileSize = std::filesystem::file_size(file, ec);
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

    std::ifstream in(file, std::ios::binary);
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

class FileBackedRangeTransport final : public IHttpRangeTransport
{
  public:
    explicit FileBackedRangeTransport(std::filesystem::path file)
        : m_File(std::move(file))
    {
    }

    HttpRangeResponse FetchRange(const std::string& /*url*/, uint64 offset, uint64 bytes) override
    {
        return ReadLocalFileRange(m_File, offset, bytes);
    }

  private:
    std::filesystem::path m_File;
};

class DirectoryBackedRangeTransport final : public IHttpRangeTransport
{
  public:
    DirectoryBackedRangeTransport(std::filesystem::path localRoot, std::string baseUrl)
        : m_LocalRoot(NormalizeDirectory(localRoot))
        , m_BaseUrl(std::move(baseUrl))
    {
        while (!m_BaseUrl.empty() && m_BaseUrl.back() == '/')
            m_BaseUrl.pop_back();
    }

    HttpRangeResponse FetchRange(const std::string& url, uint64 offset, uint64 bytes) override
    {
        HttpRangeResponse resp{};
        if (m_BaseUrl.empty())
        {
            resp.Status = HttpRangeResultStatus::Failed;
            resp.HttpStatus = 400;
            resp.Error = "Empty base URL on directory-backed range transport";
            return resp;
        }
        if (url != m_BaseUrl &&
            (!url.starts_with(m_BaseUrl) || url.size() <= m_BaseUrl.size() || url[m_BaseUrl.size()] != '/'))
        {
            resp.Status = HttpRangeResultStatus::Failed;
            resp.HttpStatus = 404;
            resp.Error = "URL does not match directory transport base URL";
            return resp;
        }
        const std::string_view encodedRel =
            url.size() == m_BaseUrl.size() ? std::string_view{} : std::string_view(url).substr(m_BaseUrl.size() + 1);
        std::string rel;
        if (!PercentDecode(encodedRel, rel) || !IsContainedRelativePath(rel))
        {
            resp.Status = HttpRangeResultStatus::Failed;
            resp.HttpStatus = 403;
            resp.Error = "Invalid or uncontained relative asset path";
            return resp;
        }
        const std::optional<std::filesystem::path> relPath = PathFromUtf8IfValid(rel);
        if (!relPath)
        {
            resp.Status = HttpRangeResultStatus::Failed;
            resp.HttpStatus = 403;
            resp.Error = "Non-UTF8 relative asset path";
            return resp;
        }
        return ReadLocalFileRange(m_LocalRoot / *relPath, offset, bytes);
    }

  private:
    std::filesystem::path m_LocalRoot;
    std::string m_BaseUrl;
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
        std::memcpy(attr.requestMethod, "GET", 4);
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
        std::string contentRangeHeader;
        if (resp.HttpStatus == 206 || resp.HttpStatus == 416)
        {
            const std::size_t hdrLen = emscripten_fetch_get_response_headers_length(fetch);
            if (hdrLen > 0)
            {
                std::string rawHeaders(hdrLen + 1u, '\0');
                emscripten_fetch_get_response_headers(fetch, rawHeaders.data(), rawHeaders.size());
                rawHeaders.resize(hdrLen);
                ParseResponseHeadersForContentRange(rawHeaders, contentRangeHeader);
            }
        }

        if (fetch->status == 416)
        {
            resp.Status = HttpRangeResultStatus::OutOfRange;
            resp.Error = "HTTP 416 Range Not Satisfiable";
            uint64 total = 0;
            if (!contentRangeHeader.empty() && ParseContentRangeUnsatisfiable(contentRangeHeader, total))
                resp.TotalSize = total;
        }
        else if (fetch->status >= 200 && fetch->status < 300 && fetch->data && fetch->numBytes > 0)
        {
            const auto* raw = reinterpret_cast<const uint8*>(fetch->data);
            resp.Bytes = ByteBuffer::CopyOf(std::span<const uint8>(raw, static_cast<std::size_t>(fetch->numBytes)));
            resp.Status = HttpRangeResultStatus::Complete;
            if (fetch->status == 200)
            {
                resp.TotalSize = static_cast<uint64>(fetch->numBytes);
            }
            else if (fetch->status == 206 && !contentRangeHeader.empty())
            {
                uint64 start = 0, end = 0, total = 0;
                if (ParseContentRangeHeader(contentRangeHeader, start, end, total) && total > 0)
                    resp.TotalSize = total;
            }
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
    header = TrimWhitespaceView(header);
    if (!StartsWithIgnoreCase(header, "bytes "))
        return false;
    header = TrimWhitespaceView(header.substr(6));

    const std::size_t dash = header.find('-');
    const std::size_t slash = header.find('/');
    if (dash == std::string_view::npos || slash == std::string_view::npos || slash < dash)
        return false;

    const auto parsedStart = ParseUnsigned(TrimWhitespaceView(header.substr(0, dash)));
    const auto parsedEnd = ParseUnsigned(TrimWhitespaceView(header.substr(dash + 1, slash - dash - 1)));
    if (!parsedStart || !parsedEnd || *parsedStart > *parsedEnd)
        return false;
    const uint64 start = *parsedStart;
    const uint64 end = *parsedEnd;

    const std::string_view totalPart = TrimWhitespaceView(header.substr(slash + 1));
    uint64 total = 0;
    if (totalPart != "*")
    {
        const auto parsedTotal = ParseUnsigned(totalPart);
        if (!parsedTotal || end >= *parsedTotal)
            return false;
        total = *parsedTotal;
    }

    outStart = start;
    outEnd = end;
    outTotal = total;
    return true;
}

bool ParseContentRangeUnsatisfiable(std::string_view header, uint64& outTotal)
{
    header = TrimWhitespaceView(header);
    if (!StartsWithIgnoreCase(header, "bytes "))
        return false;
    header = TrimWhitespaceView(header.substr(6));
    if (!header.starts_with("*/"))
        return false;
    const auto parsedTotal = ParseUnsigned(TrimWhitespaceView(header.substr(2)));
    if (!parsedTotal)
        return false;
    outTotal = *parsedTotal;
    return true;
}

bool ParseResponseHeadersForContentRange(std::string_view rawHeaders, std::string& outValue)
{
    std::size_t pos = 0;
    while (pos < rawHeaders.size())
    {
        const std::size_t lineEnd = rawHeaders.find('\n', pos);
        std::string_view line =
            lineEnd == std::string_view::npos ? rawHeaders.substr(pos) : rawHeaders.substr(pos, lineEnd - pos);
        if (!line.empty() && line.back() == '\r')
            line.remove_suffix(1);
        const std::size_t colon = line.find(':');
        if (colon != std::string_view::npos)
        {
            const std::string_view name = TrimWhitespaceView(line.substr(0, colon));
            if (name.size() == 13 && StartsWithIgnoreCase(name, "content-range"))
            {
                outValue = std::string(TrimWhitespaceView(line.substr(colon + 1)));
                return !outValue.empty();
            }
        }
        if (lineEnd == std::string_view::npos)
            break;
        pos = lineEnd + 1;
    }
    outValue.clear();
    return false;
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
                                                       uint64 cacheBudgetBytes,
                                                       uint64 minFetchBytes)
    : m_Url(std::move(url))
    , m_Transport(std::move(transport))
    , m_CacheBudgetBytes(cacheBudgetBytes)
    , m_MinFetchBytes(minFetchBytes)
{
}

void ProgressiveHttpRangeReader::SetMinFetchBytes(uint64 bytes)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_MinFetchBytes = bytes;
}

uint64 ProgressiveHttpRangeReader::MinFetchBytes() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_MinFetchBytes;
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
                std::rotate(m_Lru.begin(), it, it + 1);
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
    m_Lru.insert(m_Lru.begin(), std::move(entry));
}

HttpRangeResponse ProgressiveHttpRangeReader::ReadRange(uint64 offset, uint64 bytes)
{
    return ReadRangeInternal(offset, bytes, std::nullopt);
}

HttpRangeResponse ProgressiveHttpRangeReader::ReadRangeInternal(uint64 offset, uint64 bytes, std::optional<uint64> tailLimit)
{
    if (bytes == 0)
        return HttpRangeResponse{HttpRangeResultStatus::Complete, 206, KnownTotalSize(), ByteBuffer{}, {}};

    uint64 fetchBytes = bytes;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        ByteBuffer cached;
        if (TryReadFromCacheLocked(offset, bytes, cached))
            return HttpRangeResponse{HttpRangeResultStatus::Complete, 206, m_KnownTotalSize, std::move(cached), {}};
        if (m_MinFetchBytes > bytes)
        {
            fetchBytes = m_MinFetchBytes;
            if (m_CacheBudgetBytes > 0 && bytes <= m_CacheBudgetBytes)
                fetchBytes = std::min(fetchBytes, m_CacheBudgetBytes);
        }
    }

    if (!m_Transport)
        return HttpRangeResponse{HttpRangeResultStatus::Failed, 0, 0, ByteBuffer{}, "No HTTP range transport configured"};

    HttpRangeResponse fetched = m_Transport->FetchRange(m_Url, offset, fetchBytes);
    uint64 knownTotal = 0;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        ++m_TransportFetches;
        if (fetched.TotalSize > 0)
            m_KnownTotalSize = fetched.TotalSize;
        knownTotal = m_KnownTotalSize;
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
        if (tailLimit && offset <= total)
        {
            if (total - offset > *tailLimit)
                return HttpRangeResponse{HttpRangeResultStatus::Failed, 200, total, ByteBuffer{},
                                         "Remote file exceeds the read byte limit"};
            if (offset == 0)
            {
                fetched.TotalSize = total;
                return fetched;
            }
            bytes = total - offset;
        }
        return SliceFromBuffer(std::span<const uint8>(fetched.Bytes.Data(), fetched.Bytes.Size()),
                               0ull, offset, bytes, total, 200);
    }

    const std::span<const uint8> fetchedSpan(fetched.Bytes.Data(), fetched.Bytes.Size());
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        InsertCacheLocked(offset, fetchedSpan);
    }
    if (fetched.Bytes.Size() > bytes)
        return SliceFromBuffer(fetchedSpan, offset, offset, bytes, knownTotal, fetched.HttpStatus);
    return fetched;
}

HttpRangeResponse ProgressiveHttpRangeReader::ReadToEnd(uint64 offset, uint64 maxBytes, uint64 chunkBytes)
{
    const uint64 knownTotal = KnownTotalSize();
    if (knownTotal > 0)
    {
        if (offset > knownTotal)
            return HttpRangeResponse{HttpRangeResultStatus::OutOfRange, 416, knownTotal, ByteBuffer{}, "Offset past EOF"};
        const uint64 remaining = knownTotal - offset;
        if (remaining > maxBytes)
            return HttpRangeResponse{HttpRangeResultStatus::Failed, 0, knownTotal, ByteBuffer{},
                                     "Remote file exceeds the read byte limit"};
        if (remaining == 0)
            return HttpRangeResponse{HttpRangeResultStatus::Complete, 206, knownTotal, ByteBuffer{}, {}};
    }

    const uint64 step = std::max<uint64>(1ull, chunkBytes);
    std::vector<uint8> combined;
    uint64 cursor = offset;
    uint16 lastHttpStatus = 206;
    while (true)
    {
        const uint64 remainingBudget = maxBytes - static_cast<uint64>(combined.size());
        const uint64 known = KnownTotalSize();
        const uint64 askBytes =
            (known > 0 && known > cursor) ? (knownTotal ? known - cursor : std::min(step, known - cursor)) : step;
        const uint64 probeBytes = maxBytes == std::numeric_limits<uint64>::max()
                                      ? askBytes
                                      : std::min<uint64>(askBytes, AddSaturating(remainingBudget, uint64{1}));

        HttpRangeResponse part = ReadRangeInternal(cursor, std::max<uint64>(1ull, probeBytes), remainingBudget);
        if (part.Status == HttpRangeResultStatus::OutOfRange)
        {
            const uint64 totalAfter = KnownTotalSize();
            if (totalAfter > cursor)
                return HttpRangeResponse{HttpRangeResultStatus::Failed, 416, totalAfter, ByteBuffer{},
                                         "Range refused before the declared end of the file"};
            if (cursor == offset && (totalAfter == 0 || offset > totalAfter))
                return part;
            break;
        }
        if (part.Status != HttpRangeResultStatus::Complete)
            return part;

        lastHttpStatus = part.HttpStatus;
        if (static_cast<uint64>(part.Bytes.Size()) > remainingBudget)
        {
            return HttpRangeResponse{HttpRangeResultStatus::Failed, lastHttpStatus, KnownTotalSize(), ByteBuffer{},
                                     "Remote file exceeds the read byte limit"};
        }
        if (part.HttpStatus == 200 && combined.empty())
            return part;
        if (part.Bytes.Size() == 0)
            return HttpRangeResponse{HttpRangeResultStatus::Failed, lastHttpStatus, KnownTotalSize(), ByteBuffer{},
                                     "Empty response before the end of the file"};
        const uint64 totalNow = KnownTotalSize();
        if (totalNow > cursor && totalNow - cursor > remainingBudget)
            return HttpRangeResponse{HttpRangeResultStatus::Failed, lastHttpStatus, totalNow, ByteBuffer{},
                                     "Remote file exceeds the read byte limit"};
        if (combined.empty() && totalNow > cursor && part.Bytes.Size() == totalNow - cursor)
        {
            part.TotalSize = totalNow;
            return part;
        }
        combined.insert(combined.end(), part.Bytes.Data(), part.Bytes.Data() + part.Bytes.Size());
        cursor += part.Bytes.Size();

        // A server can cap each partial response independently of the requested range.
        if (part.HttpStatus == 200 || (totalNow > 0 && cursor >= totalNow))
            break;
    }

    HttpRangeResponse result{};
    result.Status = HttpRangeResultStatus::Complete;
    result.HttpStatus = lastHttpStatus;
    result.TotalSize = KnownTotalSize() > 0 ? KnownTotalSize() : cursor;
    result.Bytes = ByteBuffer::CopyOf(combined);
    return result;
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

    for (std::size_t i = 0; i < batches.size(); ++i)
    {
        const auto& batch = batches[i];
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
        // A server ignoring Range already returned every remaining batch, even with no cache.
        const std::size_t end = fetched.HttpStatus == 200 ? batches.size() : i + 1;
        for (std::size_t j = i; j < end; ++j)
        {
            for (std::size_t missIdx : batches[j].RequestIndices)
            {
                const std::size_t origIdx = missOriginalIndices[missIdx];
                const HttpRangeRequest& req = requests[origIdx];
                results[origIdx] = SliceFromBuffer(span, chunkBase, req.Offset, req.Bytes, total, fetched.HttpStatus);
            }
        }
        if (fetched.HttpStatus == 200)
            break;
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

std::shared_ptr<IHttpRangeTransport> CreateDirectoryBackedRangeTransport(const std::filesystem::path& localRoot,
                                                                         std::string baseUrl)
{
    return std::make_shared<DirectoryBackedRangeTransport>(localRoot, std::move(baseUrl));
}

#if defined(__EMSCRIPTEN__)
std::shared_ptr<IHttpRangeTransport> CreateEmscriptenFetchRangeTransport()
{
    return std::make_shared<EmscriptenFetchRangeTransport>();
}
#endif

} // namespace GameEngine::FileSystem
