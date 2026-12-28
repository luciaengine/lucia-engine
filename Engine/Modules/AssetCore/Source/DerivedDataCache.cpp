#include "AssetCore/DerivedDataCache.h"

#include "FileSystem/RenameWithRetry.h"
#include "FileSystem/SharedFileRead.h"
#include "Logger/Logger.h"
#include "Types/Fnv1a.h"
#include "Types/LittleEndianReader.h"
#include "Types/LittleEndianWriter.h"
#include "Types/PathUtils.h"
#include "Types/Sha256.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <system_error>

#if defined(_WIN32)
#include <io.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace GameEngine::AssetCore
{

namespace
{

constexpr std::array<std::uint8_t, 8> kEntryMagic = {'G', 'E', 'D', 'D', 'C', '0', '0', '1'};
constexpr std::size_t kEntryHeaderBytes = 24u; // magic(8) + payloadSize(8) + fnv1a64(8)
constexpr std::string_view kEntryExtension = ".ddc";
constexpr std::string_view kHexDigits = "0123456789abcdef";

std::string BytesToLowerHex(std::span<const std::uint8_t> bytes)
{
    std::string hex;
    hex.reserve(bytes.size() * 2u);
    for (const std::uint8_t byte : bytes)
    {
        hex.push_back(kHexDigits[(byte >> 4u) & 0xFu]);
        hex.push_back(kHexDigits[byte & 0xFu]);
    }
    return hex;
}

std::string Uint64ToLowerHex(std::uint64_t value)
{
    std::string hex(16u, '0');
    for (int i = 15; i >= 0; --i)
    {
        hex[static_cast<std::size_t>(i)] = kHexDigits[value & 0xFu];
        value >>= 4u;
    }
    return hex;
}

std::filesystem::path EntryRelativePath(const DerivedDataKey& key)
{
    const std::string shaHex = key.HexDigest();
    const std::string shard = shaHex.substr(0u, 2u);
    const std::string filename = key.FnvHex() + "_" + shaHex + std::string(kEntryExtension);
    return std::filesystem::path(key.Namespace) / shard / filename;
}

std::filesystem::path MakeUniqueTempFile(const std::filesystem::path& targetPath)
{
    static std::atomic<std::uint64_t> s_Counter{1u};
    const std::uint64_t id = s_Counter.fetch_add(1u, std::memory_order_relaxed);
    std::filesystem::path temp = targetPath;
    temp += ".tmp." + std::to_string(id);
    return temp;
}

void RemoveQuietly(const std::filesystem::path& path) noexcept
{
    std::error_code ec;
    std::filesystem::remove(path, ec);
}

bool WriteEnvelopeBytes(const std::filesystem::path& targetPath,
                        std::span<const std::uint8_t> payload,
                        std::uint64_t& outTotalBytes)
{
    outTotalBytes = 0u;
    const std::filesystem::path parent = targetPath.parent_path();
    std::error_code ec;
    if (!parent.empty())
    {
        std::filesystem::create_directories(parent, ec);
        if (ec)
            return false;
    }

    std::vector<std::uint8_t> encoded;
    encoded.reserve(kEntryHeaderBytes + payload.size());
    encoded.insert(encoded.end(), kEntryMagic.begin(), kEntryMagic.end());
    LittleEndianWriter writer(encoded);
    writer.Write<std::uint64_t>(static_cast<std::uint64_t>(payload.size()));
    writer.Write<std::uint64_t>(Hashing::Fnv1a64(payload.data(), payload.size()));
    encoded.insert(encoded.end(), payload.begin(), payload.end());

    const std::filesystem::path tempPath = MakeUniqueTempFile(targetPath);
    bool wroteOk = false;

#if defined(_WIN32)
    FILE* file = nullptr;
    if (_wfopen_s(&file, tempPath.c_str(), L"wb") == 0 && file != nullptr)
    {
        std::size_t offset = 0u;
        wroteOk = true;
        while (offset < encoded.size())
        {
            const std::size_t written = std::fwrite(encoded.data() + offset, 1u, encoded.size() - offset, file);
            if (written == 0u)
            {
                wroteOk = false;
                break;
            }
            offset += written;
        }
        if (wroteOk)
            wroteOk = std::fflush(file) == 0 && _commit(_fileno(file)) == 0;
        if (std::fclose(file) != 0)
            wroteOk = false;
    }
#else
    const int fd = ::open(tempPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0)
    {
        std::size_t offset = 0u;
        wroteOk = true;
        while (offset < encoded.size())
        {
            const ssize_t written = ::write(fd, encoded.data() + offset, encoded.size() - offset);
            if (written < 0)
            {
                if (errno == EINTR)
                    continue;
                wroteOk = false;
                break;
            }
            offset += static_cast<std::size_t>(written);
        }
        if (wroteOk && ::fsync(fd) != 0)
            wroteOk = false;
        if (::close(fd) != 0)
            wroteOk = false;
    }
#endif

    if (!wroteOk)
    {
        RemoveQuietly(tempPath);
        return false;
    }

    std::error_code renameError;
    if (!FileSystem::RenameWithRetry(tempPath, targetPath, nullptr, renameError))
    {
        RemoveQuietly(tempPath);
        return false;
    }

    outTotalBytes = static_cast<std::uint64_t>(encoded.size());
    return true;
}

DerivedDataStatus ReadEnvelopeBytes(const std::filesystem::path& path,
                                    std::vector<std::uint8_t>& outPayload,
                                    bool verifyChecksum)
{
    outPayload.clear();
    std::error_code ec;
    if (!std::filesystem::exists(path, ec) || ec)
        return DerivedDataStatus::NotFound;

    ByteBuffer raw;
    if (!ReadFileBytesShared(path, raw))
        return DerivedDataStatus::IoError;

    const std::span<const std::uint8_t> bytes(raw.Data(), raw.Size());
    if (bytes.size() < kEntryHeaderBytes)
        return DerivedDataStatus::Corrupted;

    LittleEndianReader reader(bytes);
    const std::uint8_t* magicPtr = nullptr;
    std::uint64_t payloadSize = 0u;
    std::uint64_t storedFnv = 0u;
    if (!reader.Take(kEntryMagic.size(), magicPtr) ||
        std::memcmp(magicPtr, kEntryMagic.data(), kEntryMagic.size()) != 0 ||
        !reader.Read(payloadSize) ||
        !reader.Read(storedFnv))
    {
        return DerivedDataStatus::Corrupted;
    }

    if (bytes.size() - kEntryHeaderBytes != payloadSize)
        return DerivedDataStatus::Corrupted;

    const std::span<const std::uint8_t> payload = bytes.subspan(kEntryHeaderBytes, static_cast<std::size_t>(payloadSize));
    if (verifyChecksum && Hashing::Fnv1a64(payload.data(), payload.size()) != storedFnv)
        return DerivedDataStatus::Corrupted;

    outPayload.assign(payload.begin(), payload.end());
    return DerivedDataStatus::Ok;
}

std::string TrimTrailingSlashes(std::string url)
{
    while (!url.empty() && url.back() == '/')
        url.pop_back();
    return url;
}

std::string CanonicalKeyFromDiskPath(const std::filesystem::path& root, const std::filesystem::path& entryPath)
{
    std::error_code ec;
    const std::filesystem::path rel = std::filesystem::relative(entryPath, root, ec);
    if (ec || rel.empty())
        return PathToUtf8(entryPath);

    auto it = rel.begin();
    const std::string ns = it != rel.end() ? PathToUtf8(*it++) : std::string();
    const std::string stem = PathToUtf8(entryPath.stem());
    const std::size_t underscore = stem.find('_');
    if (ns.empty() || underscore == std::string::npos || underscore + 1u >= stem.size())
        return PathToUtf8(rel);
    return ns + ":" + stem.substr(0u, underscore) + ":" + stem.substr(underscore + 1u);
}

} // namespace

const char* ToString(DerivedDataStatus status) noexcept
{
    switch (status)
    {
    case DerivedDataStatus::Ok: return "Ok";
    case DerivedDataStatus::NotFound: return "NotFound";
    case DerivedDataStatus::InvalidKey: return "InvalidKey";
    case DerivedDataStatus::Corrupted: return "Corrupted";
    case DerivedDataStatus::IoError: return "IoError";
    case DerivedDataStatus::RemoteError: return "RemoteError";
    case DerivedDataStatus::SkippedOversize: return "SkippedOversize";
    }
    return "Unknown";
}

DerivedDataKey DerivedDataKey::FromBytes(std::string_view ns, std::span<const std::uint8_t> content)
{
    DerivedDataKey key;
    key.Namespace = ToLowerAscii(TrimWhitespaceView(ns));
    key.FnvHash = Hashing::Fnv1a64(content.data(), content.size());
    const std::string_view view(reinterpret_cast<const char*>(content.data()), content.size());
    key.Sha256Hash = Hashing::Sha256(view);
    return key;
}

DerivedDataKey DerivedDataKey::FromParts(std::string_view ns, std::span<const std::string_view> parts)
{
    std::string combined;
    std::size_t reserveBytes = parts.size() * sizeof(std::uint64_t);
    for (const std::string_view part : parts)
        reserveBytes += part.size();
    combined.reserve(reserveBytes);

    for (const std::string_view part : parts)
    {
        const std::uint64_t len = static_cast<std::uint64_t>(part.size());
        for (std::size_t i = 0u; i < sizeof(std::uint64_t); ++i)
            combined.push_back(static_cast<char>((len >> (8u * i)) & 0xFFu));
        combined.append(part.data(), part.size());
    }

    const std::span<const std::uint8_t> bytes(reinterpret_cast<const std::uint8_t*>(combined.data()), combined.size());
    return FromBytes(ns, bytes);
}

bool DerivedDataKey::IsValid() const noexcept
{
    if (Namespace.empty() || Namespace.find('/') != std::string::npos)
        return false;
    return IsContainedRelativePath(Namespace);
}

std::string DerivedDataKey::HexDigest() const
{
    return BytesToLowerHex(Sha256Hash);
}

std::string DerivedDataKey::FnvHex() const
{
    return Uint64ToLowerHex(FnvHash);
}

std::string DerivedDataKey::CanonicalKey() const
{
    return Namespace + ":" + FnvHex() + ":" + HexDigest();
}

FileShareDerivedDataStore::FileShareDerivedDataStore(std::filesystem::path rootDirectory)
    : m_RootDirectory(std::move(rootDirectory))
{
}

DerivedDataStatus FileShareDerivedDataStore::Exists(const DerivedDataKey& key) const
{
    if (!key.IsValid())
        return DerivedDataStatus::InvalidKey;
    if (m_RootDirectory.empty())
        return DerivedDataStatus::IoError;
    std::error_code ec;
    const bool exists = std::filesystem::exists(m_RootDirectory / EntryRelativePath(key), ec);
    if (ec)
        return DerivedDataStatus::IoError;
    return exists ? DerivedDataStatus::Ok : DerivedDataStatus::NotFound;
}

DerivedDataStatus FileShareDerivedDataStore::Fetch(const DerivedDataKey& key,
                                                   std::vector<std::uint8_t>& outBytes) const
{
    if (!key.IsValid())
        return DerivedDataStatus::InvalidKey;
    if (m_RootDirectory.empty())
        return DerivedDataStatus::IoError;
    return ReadEnvelopeBytes(m_RootDirectory / EntryRelativePath(key), outBytes, true);
}

DerivedDataStatus FileShareDerivedDataStore::Store(const DerivedDataKey& key, std::span<const std::uint8_t> bytes)
{
    if (!key.IsValid())
        return DerivedDataStatus::InvalidKey;
    if (m_RootDirectory.empty())
        return DerivedDataStatus::IoError;
    std::uint64_t totalWritten = 0u;
    return WriteEnvelopeBytes(m_RootDirectory / EntryRelativePath(key), bytes, totalWritten)
               ? DerivedDataStatus::Ok
               : DerivedDataStatus::IoError;
}

HttpDerivedDataRemoteStore::HttpDerivedDataRemoteStore(std::string baseUrl,
                                                       HttpDerivedDataTransportFn transport,
                                                       std::string bearerToken)
    : m_BaseUrl(TrimTrailingSlashes(std::move(baseUrl)))
    , m_Transport(std::move(transport))
    , m_BearerToken(std::move(bearerToken))
{
}

std::string HttpDerivedDataRemoteStore::BuildEntryUrl(const DerivedDataKey& key) const
{
    return m_BaseUrl + "/v1/ddc/" + key.Namespace + "/" + key.FnvHex() + "-" + key.HexDigest();
}

std::vector<std::pair<std::string, std::string>> HttpDerivedDataRemoteStore::BuildCommonHeaders(
    const DerivedDataKey& key) const
{
    std::vector<std::pair<std::string, std::string>> headers;
    headers.emplace_back("X-DDC-Key", key.CanonicalKey());
    headers.emplace_back("X-DDC-Digest-SHA256", key.HexDigest());
    if (!m_BearerToken.empty())
        headers.emplace_back("Authorization", "Bearer " + m_BearerToken);
    return headers;
}

DerivedDataStatus HttpDerivedDataRemoteStore::Exists(const DerivedDataKey& key) const
{
    if (!key.IsValid())
        return DerivedDataStatus::InvalidKey;
    if (!m_Transport || m_BaseUrl.empty())
        return DerivedDataStatus::RemoteError;

    HttpDerivedDataRequest request;
    request.Method = "HEAD";
    request.Url = BuildEntryUrl(key);
    request.Headers = BuildCommonHeaders(key);
    const HttpDerivedDataResponse response = m_Transport(request);
    if (response.StatusCode == 200 || response.StatusCode == 204)
        return DerivedDataStatus::Ok;
    if (response.StatusCode == 404)
        return DerivedDataStatus::NotFound;
    return DerivedDataStatus::RemoteError;
}

DerivedDataStatus HttpDerivedDataRemoteStore::Fetch(const DerivedDataKey& key,
                                                    std::vector<std::uint8_t>& outBytes) const
{
    outBytes.clear();
    if (!key.IsValid())
        return DerivedDataStatus::InvalidKey;
    if (!m_Transport || m_BaseUrl.empty())
        return DerivedDataStatus::RemoteError;

    HttpDerivedDataRequest request;
    request.Method = "GET";
    request.Url = BuildEntryUrl(key);
    request.Headers = BuildCommonHeaders(key);
    const HttpDerivedDataResponse response = m_Transport(request);
    if (response.StatusCode == 200)
    {
        outBytes = response.Body;
        return DerivedDataStatus::Ok;
    }
    if (response.StatusCode == 404)
        return DerivedDataStatus::NotFound;
    return DerivedDataStatus::RemoteError;
}

DerivedDataStatus HttpDerivedDataRemoteStore::Store(const DerivedDataKey& key, std::span<const std::uint8_t> bytes)
{
    if (!key.IsValid())
        return DerivedDataStatus::InvalidKey;
    if (!m_Transport || m_BaseUrl.empty())
        return DerivedDataStatus::RemoteError;

    HttpDerivedDataRequest request;
    request.Method = "PUT";
    request.Url = BuildEntryUrl(key);
    request.Headers = BuildCommonHeaders(key);
    request.Headers.emplace_back("Content-Type", "application/octet-stream");
    request.Body.assign(bytes.begin(), bytes.end());
    const HttpDerivedDataResponse response = m_Transport(request);
    if (response.StatusCode == 200 || response.StatusCode == 201 || response.StatusCode == 204)
        return DerivedDataStatus::Ok;
    return DerivedDataStatus::RemoteError;
}

DerivedDataCache::DerivedDataCache(DerivedDataCacheConfig config,
                                   std::shared_ptr<IDerivedDataRemoteStore> remoteStore)
    : m_Config(std::move(config))
    , m_RemoteStore(std::move(remoteStore))
{
    if (!m_Config.LocalRoot.empty())
    {
        std::error_code ec;
        std::filesystem::create_directories(m_Config.LocalRoot, ec);
        ScanExistingLocalEntries();
    }
}

void DerivedDataCache::SetRemoteStore(std::shared_ptr<IDerivedDataRemoteStore> remoteStore)
{
    std::lock_guard<std::mutex> lock(m_RemoteMutex);
    m_RemoteStore = std::move(remoteStore);
}

std::shared_ptr<IDerivedDataRemoteStore> DerivedDataCache::GetRemoteStoreSnapshot() const
{
    std::lock_guard<std::mutex> lock(m_RemoteMutex);
    return m_RemoteStore;
}

void DerivedDataCache::ScanExistingLocalEntries()
{
    struct DiscoveredFile
    {
        std::string CanonicalKey;
        std::filesystem::path Path;
        std::uint64_t SizeBytes = 0u;
        std::filesystem::file_time_type LastWrite{};
    };

    std::error_code ec;
    if (!std::filesystem::exists(m_Config.LocalRoot, ec) || ec)
        return;

    std::vector<DiscoveredFile> discovered;
    for (const auto& dirEntry : std::filesystem::recursive_directory_iterator(
             m_Config.LocalRoot, std::filesystem::directory_options::skip_permission_denied, ec))
    {
        if (ec)
            break;
        std::error_code fileEc;
        if (!dirEntry.is_regular_file(fileEc) || fileEc)
            continue;
        const std::filesystem::path& path = dirEntry.path();
        if (LowerCaseExtension(path) != kEntryExtension)
            continue;
        const auto size = dirEntry.file_size(fileEc);
        if (fileEc)
            continue;
        const auto mtime = dirEntry.last_write_time(fileEc);
        discovered.push_back(DiscoveredFile{
            CanonicalKeyFromDiskPath(m_Config.LocalRoot, path),
            path,
            static_cast<std::uint64_t>(size),
            fileEc ? std::filesystem::file_time_type{} : mtime,
        });
    }

    // Sort newest first so LRU order matches prior disk access recency on restart.
    std::sort(discovered.begin(), discovered.end(), [](const DiscoveredFile& a, const DiscoveredFile& b) {
        return a.LastWrite > b.LastWrite;
    });

    std::lock_guard<std::mutex> lock(m_IndexMutex);
    m_LruList.clear();
    m_Index.clear();
    m_TotalLocalBytes = 0u;

    for (DiscoveredFile& file : discovered)
    {
        if (m_Index.contains(file.CanonicalKey))
            continue;
        m_LruList.push_back(LruEntry{file.CanonicalKey, std::move(file.Path), file.SizeBytes});
        auto it = std::prev(m_LruList.end());
        m_Index.emplace(it->CanonicalKey, it);
        m_TotalLocalBytes += file.SizeBytes;
    }

    if (m_Config.MaxLocalBytes > 0u)
        EvictLocked(m_Config.MaxLocalBytes);
    RefreshMetricsFootprintLocked();
}

bool DerivedDataCache::ContainsLocal(const DerivedDataKey& key) const
{
    if (!key.IsValid())
        return false;
    std::lock_guard<std::mutex> lock(m_IndexMutex);
    return m_Index.contains(key.CanonicalKey());
}

DerivedDataGetResult DerivedDataCache::Get(const DerivedDataKey& key)
{
    DerivedDataGetResult result;
    if (!key.IsValid())
    {
        result.Status = DerivedDataStatus::InvalidKey;
        return result;
    }

    const std::string canonicalKey = key.CanonicalKey();
    std::filesystem::path localPath;
    bool indexedLocally = false;
    {
        std::lock_guard<std::mutex> lock(m_IndexMutex);
        const auto it = m_Index.find(canonicalKey);
        if (it != m_Index.end())
        {
            indexedLocally = true;
            localPath = it->second->FilePath;
            m_LruList.splice(m_LruList.begin(), m_LruList, it->second);
        }
    }

    if (indexedLocally)
    {
        const DerivedDataStatus readStatus =
            ReadEnvelopeBytes(localPath, result.Data, m_Config.VerifyIntegrityOnRead);
        if (readStatus == DerivedDataStatus::Ok)
        {
            result.Status = DerivedDataStatus::Ok;
            result.FromRemote = false;
            m_LocalHits.fetch_add(1u, std::memory_order_relaxed);
            m_BytesReadLocal.fetch_add(static_cast<std::uint64_t>(result.Data.size()), std::memory_order_relaxed);
            return result;
        }

        // Purge stale or damaged local index entry and fall through to remote recovery if available.
        {
            std::lock_guard<std::mutex> lock(m_IndexMutex);
            EraseEntryLocked(canonicalKey, false);
            RefreshMetricsFootprintLocked();
        }
        if (readStatus == DerivedDataStatus::Corrupted)
        {
            m_CorruptEntriesPurged.fetch_add(1u, std::memory_order_relaxed);
            Logger::Log::Warning("DerivedDataCache purged corrupted entry {}", canonicalKey);
        }
    }

    m_LocalMisses.fetch_add(1u, std::memory_order_relaxed);

    const std::shared_ptr<IDerivedDataRemoteStore> remote = GetRemoteStoreSnapshot();
    if (!m_Config.ReadFromRemote || !remote)
    {
        result.Status = DerivedDataStatus::NotFound;
        return result;
    }

    const DerivedDataStatus remoteStatus = remote->Fetch(key, result.Data);
    if (remoteStatus == DerivedDataStatus::Ok)
    {
        result.Status = DerivedDataStatus::Ok;
        result.FromRemote = true;
        m_RemoteHits.fetch_add(1u, std::memory_order_relaxed);
        m_BytesReadRemote.fetch_add(static_cast<std::uint64_t>(result.Data.size()), std::memory_order_relaxed);
        if (m_Config.PopulateLocalOnRemoteHit)
        {
            const DerivedDataStatus writeStatus = WriteLocalEntry(key, result.Data);
            if (writeStatus == DerivedDataStatus::IoError)
                Logger::Log::Warning("DerivedDataCache failed to populate local entry {}", canonicalKey);
        }
        return result;
    }

    if (remoteStatus == DerivedDataStatus::NotFound)
    {
        m_RemoteMisses.fetch_add(1u, std::memory_order_relaxed);
        result.Status = DerivedDataStatus::NotFound;
    }
    else
    {
        m_RemoteErrors.fetch_add(1u, std::memory_order_relaxed);
        result.Status = DerivedDataStatus::RemoteError;
    }
    return result;
}

DerivedDataStatus DerivedDataCache::WriteLocalEntry(const DerivedDataKey& key, std::span<const std::uint8_t> bytes)
{
    if (m_Config.LocalRoot.empty())
        return DerivedDataStatus::IoError;

    const std::uint64_t estimatedEnvelopeBytes = kEntryHeaderBytes + static_cast<std::uint64_t>(bytes.size());
    if (m_Config.MaxLocalBytes > 0u && estimatedEnvelopeBytes > m_Config.MaxLocalBytes)
        return DerivedDataStatus::SkippedOversize;

    const std::filesystem::path targetPath = m_Config.LocalRoot / EntryRelativePath(key);
    std::uint64_t totalWritten = 0u;
    if (!WriteEnvelopeBytes(targetPath, bytes, totalWritten))
    {
        m_LocalWriteErrors.fetch_add(1u, std::memory_order_relaxed);
        return DerivedDataStatus::IoError;
    }

    const std::string canonicalKey = key.CanonicalKey();
    {
        std::lock_guard<std::mutex> lock(m_IndexMutex);
        const auto existing = m_Index.find(canonicalKey);
        if (existing != m_Index.end())
        {
            m_TotalLocalBytes -= existing->second->SizeBytes;
            existing->second->SizeBytes = totalWritten;
            existing->second->FilePath = targetPath;
            m_LruList.splice(m_LruList.begin(), m_LruList, existing->second);
        }
        else
        {
            m_LruList.push_front(LruEntry{canonicalKey, targetPath, totalWritten});
            m_Index.emplace(canonicalKey, m_LruList.begin());
        }
        m_TotalLocalBytes += totalWritten;
        if (m_Config.MaxLocalBytes > 0u)
            EvictLocked(m_Config.MaxLocalBytes);
        RefreshMetricsFootprintLocked();
    }

    m_LocalWrites.fetch_add(1u, std::memory_order_relaxed);
    m_BytesWrittenLocal.fetch_add(totalWritten, std::memory_order_relaxed);
    return DerivedDataStatus::Ok;
}

DerivedDataStatus DerivedDataCache::Put(const DerivedDataKey& key, std::span<const std::uint8_t> bytes)
{
    if (!key.IsValid())
        return DerivedDataStatus::InvalidKey;

    const DerivedDataStatus localStatus = WriteLocalEntry(key, bytes);
    const std::shared_ptr<IDerivedDataRemoteStore> remote = GetRemoteStoreSnapshot();
    if (m_Config.WriteThroughToRemote && remote)
    {
        const DerivedDataStatus remoteStatus = remote->Store(key, bytes);
        if (remoteStatus == DerivedDataStatus::Ok)
        {
            m_RemoteUploads.fetch_add(1u, std::memory_order_relaxed);
            m_BytesUploadedRemote.fetch_add(static_cast<std::uint64_t>(bytes.size()), std::memory_order_relaxed);
        }
        else
        {
            m_RemoteUploadErrors.fetch_add(1u, std::memory_order_relaxed);
            if (localStatus == DerivedDataStatus::SkippedOversize)
                return DerivedDataStatus::RemoteError;
        }
    }
    return localStatus;
}

bool DerivedDataCache::RemoveLocal(const DerivedDataKey& key)
{
    if (!key.IsValid())
        return false;
    const std::string canonicalKey = key.CanonicalKey();
    std::lock_guard<std::mutex> lock(m_IndexMutex);
    if (!m_Index.contains(canonicalKey))
        return false;
    EraseEntryLocked(canonicalKey, false);
    RefreshMetricsFootprintLocked();
    return true;
}

std::uint64_t DerivedDataCache::EvictToLimit(std::uint64_t maxBytes)
{
    std::lock_guard<std::mutex> lock(m_IndexMutex);
    const std::uint64_t evicted = EvictLocked(maxBytes);
    RefreshMetricsFootprintLocked();
    return evicted;
}

void DerivedDataCache::ClearLocal()
{
    std::lock_guard<std::mutex> lock(m_IndexMutex);
    for (const LruEntry& entry : m_LruList)
        RemoveQuietly(entry.FilePath);
    m_LruList.clear();
    m_Index.clear();
    m_TotalLocalBytes = 0u;
    RefreshMetricsFootprintLocked();
}

std::uint64_t DerivedDataCache::EvictLocked(std::uint64_t maxBytes)
{
    std::uint64_t evictedCount = 0u;
    while (m_TotalLocalBytes > maxBytes && !m_LruList.empty())
    {
        const LruEntry victim = m_LruList.back();
        EraseEntryLocked(victim.CanonicalKey, true);
        ++evictedCount;
    }
    return evictedCount;
}

void DerivedDataCache::EraseEntryLocked(const std::string& canonicalKey, bool countAsEviction)
{
    const auto it = m_Index.find(canonicalKey);
    if (it == m_Index.end())
        return;

    const LruEntry entry = *it->second;
    RemoveQuietly(entry.FilePath);
    m_TotalLocalBytes -= std::min(m_TotalLocalBytes, entry.SizeBytes);
    m_LruList.erase(it->second);
    m_Index.erase(it);

    if (countAsEviction)
    {
        m_Evictions.fetch_add(1u, std::memory_order_relaxed);
        m_BytesEvicted.fetch_add(entry.SizeBytes, std::memory_order_relaxed);
    }
}

void DerivedDataCache::RefreshMetricsFootprintLocked() noexcept
{
    m_CurrentLocalBytes.store(m_TotalLocalBytes, std::memory_order_relaxed);
    m_CurrentLocalEntryCount.store(static_cast<std::uint64_t>(m_Index.size()), std::memory_order_relaxed);
}

std::shared_ptr<DerivedDataAsyncOp<DerivedDataGetResult>> DerivedDataCache::GetAsync(
    DerivedDataKey key,
    const DerivedDataTaskDispatcher& dispatcher)
{
    auto op = std::make_shared<DerivedDataAsyncOp<DerivedDataGetResult>>();
    auto task = [this, key = std::move(key), op]() mutable {
        op->Complete(Get(key));
    };
    if (dispatcher)
        dispatcher(std::move(task));
    else
        task();
    return op;
}

std::shared_ptr<DerivedDataAsyncOp<DerivedDataStatus>> DerivedDataCache::PutAsync(
    DerivedDataKey key,
    std::vector<std::uint8_t> bytes,
    const DerivedDataTaskDispatcher& dispatcher)
{
    auto op = std::make_shared<DerivedDataAsyncOp<DerivedDataStatus>>();
    auto task = [this, key = std::move(key), bytes = std::move(bytes), op]() mutable {
        op->Complete(Put(key, bytes));
    };
    if (dispatcher)
        dispatcher(std::move(task));
    else
        task();
    return op;
}

DerivedDataMetrics DerivedDataCache::GetMetrics() const noexcept
{
    DerivedDataMetrics metrics;
    metrics.LocalHits = m_LocalHits.load(std::memory_order_relaxed);
    metrics.LocalMisses = m_LocalMisses.load(std::memory_order_relaxed);
    metrics.RemoteHits = m_RemoteHits.load(std::memory_order_relaxed);
    metrics.RemoteMisses = m_RemoteMisses.load(std::memory_order_relaxed);
    metrics.RemoteErrors = m_RemoteErrors.load(std::memory_order_relaxed);
    metrics.LocalWrites = m_LocalWrites.load(std::memory_order_relaxed);
    metrics.LocalWriteErrors = m_LocalWriteErrors.load(std::memory_order_relaxed);
    metrics.RemoteUploads = m_RemoteUploads.load(std::memory_order_relaxed);
    metrics.RemoteUploadErrors = m_RemoteUploadErrors.load(std::memory_order_relaxed);
    metrics.CorruptEntriesPurged = m_CorruptEntriesPurged.load(std::memory_order_relaxed);
    metrics.Evictions = m_Evictions.load(std::memory_order_relaxed);
    metrics.BytesReadLocal = m_BytesReadLocal.load(std::memory_order_relaxed);
    metrics.BytesReadRemote = m_BytesReadRemote.load(std::memory_order_relaxed);
    metrics.BytesWrittenLocal = m_BytesWrittenLocal.load(std::memory_order_relaxed);
    metrics.BytesUploadedRemote = m_BytesUploadedRemote.load(std::memory_order_relaxed);
    metrics.BytesEvicted = m_BytesEvicted.load(std::memory_order_relaxed);
    metrics.CurrentLocalBytes = m_CurrentLocalBytes.load(std::memory_order_relaxed);
    metrics.CurrentLocalEntryCount = m_CurrentLocalEntryCount.load(std::memory_order_relaxed);
    return metrics;
}

void DerivedDataCache::ResetCounters() noexcept
{
    m_LocalHits.store(0u, std::memory_order_relaxed);
    m_LocalMisses.store(0u, std::memory_order_relaxed);
    m_RemoteHits.store(0u, std::memory_order_relaxed);
    m_RemoteMisses.store(0u, std::memory_order_relaxed);
    m_RemoteErrors.store(0u, std::memory_order_relaxed);
    m_LocalWrites.store(0u, std::memory_order_relaxed);
    m_LocalWriteErrors.store(0u, std::memory_order_relaxed);
    m_RemoteUploads.store(0u, std::memory_order_relaxed);
    m_RemoteUploadErrors.store(0u, std::memory_order_relaxed);
    m_CorruptEntriesPurged.store(0u, std::memory_order_relaxed);
    m_Evictions.store(0u, std::memory_order_relaxed);
    m_BytesReadLocal.store(0u, std::memory_order_relaxed);
    m_BytesReadRemote.store(0u, std::memory_order_relaxed);
    m_BytesWrittenLocal.store(0u, std::memory_order_relaxed);
    m_BytesUploadedRemote.store(0u, std::memory_order_relaxed);
    m_BytesEvicted.store(0u, std::memory_order_relaxed);
}

} // namespace GameEngine::AssetCore
