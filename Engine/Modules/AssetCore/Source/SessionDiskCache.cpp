#include "AssetCore/SessionDiskCache.h"

#include "Types/Fnv1a.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace GameEngine::AssetCore
{
namespace
{

constexpr uint32 kCacheMagic = 0x4344534Cu; // 'LSDC'
constexpr uint32 kCacheVersion = 1u;
constexpr const char* kBaseFingerprintFile = "base.fingerprint";
constexpr const char* kCacheExtension = ".cache";

struct CacheFileHeader
{
    uint32 Magic = kCacheMagic;
    uint32 Version = kCacheVersion;
    uint64 InputFingerprint = 0u;
    uint64 PayloadChecksum = 0u;
    uint64 PayloadSize = 0u;
};

std::string SanitizeKey(std::string_view rawKey)
{
    std::string out;
    out.reserve(rawKey.size());
    for (char c : rawKey)
    {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.';
        out.push_back(ok ? c : '_');
    }
    if (out.empty())
        out = "empty";
    return out;
}

std::atomic<int> gSteadyVerifyOverride{-1}; // -1 unset, 0 false, 1 true

} // namespace

SessionDiskCache::SessionDiskCache(
    std::filesystem::path cacheDir,
    uint64 baseFingerprint,
    uint64 maxBytes)
    : m_CacheDir(std::move(cacheDir)),
      m_BaseFingerprint(baseFingerprint),
      m_MaxBytes(maxBytes)
{
    std::error_code ec;
    std::filesystem::create_directories(m_CacheDir, ec);

    const std::filesystem::path basePath = m_CacheDir / kBaseFingerprintFile;
    bool epochMatches = false;
    if (FILE* fp = std::fopen(basePath.string().c_str(), "rb"))
    {
        uint64 storedBase = 0u;
        if (std::fread(&storedBase, sizeof(storedBase), 1u, fp) == 1u && storedBase == m_BaseFingerprint)
        {
            epochMatches = true;
        }
        std::fclose(fp);
    }

    if (!epochMatches)
    {
        for (const auto& entry : std::filesystem::directory_iterator(m_CacheDir, ec))
        {
            if (entry.is_regular_file() && entry.path().extension() == kCacheExtension)
            {
                std::error_code rmEc;
                std::filesystem::remove(entry.path(), rmEc);
            }
        }
        if (FILE* fp = std::fopen(basePath.string().c_str(), "wb"))
        {
            std::fwrite(&m_BaseFingerprint, sizeof(m_BaseFingerprint), 1u, fp);
            std::fclose(fp);
        }
    }

    ScanExistingEntriesLocked();
}

SessionDiskCache SessionDiskCache::Open(
    const std::filesystem::path& cacheDir,
    uint64 baseFingerprint,
    uint64 maxBytes)
{
    return SessionDiskCache(cacheDir, baseFingerprint, maxBytes);
}

std::filesystem::path SessionDiskCache::PathForKeyLocked(std::string_view keyName) const
{
    return m_CacheDir / (SanitizeKey(keyName) + kCacheExtension);
}

void SessionDiskCache::ScanExistingEntriesLocked()
{
    m_Entries.Clear();
    m_TotalBytes = 0u;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(m_CacheDir, ec))
    {
        if (!entry.is_regular_file() || entry.path().extension() != kCacheExtension)
            continue;
        const std::string stem = entry.path().stem().string();
        const uint64 size = static_cast<uint64>(entry.file_size(ec));
        EntryMeta meta{};
        meta.SizeBytes = size;
        meta.LastAccessOrder = m_AccessCounter++;
        meta.TouchedThisSession = false;
        m_Entries.InsertOrAssign(stem, meta);
        m_TotalBytes += size;
    }
}

void SessionDiskCache::EvictColdEntriesLocked()
{
    if (m_MaxBytes == 0u || m_TotalBytes <= m_MaxBytes)
        return;

    while (m_TotalBytes > m_MaxBytes)
    {
        std::string victimKey;
        uint64 oldestAccess = UINT64_MAX;
        for (const auto& [key, meta] : m_Entries)
        {
            if (meta.TouchedThisSession)
                continue;
            if (meta.LastAccessOrder < oldestAccess)
            {
                oldestAccess = meta.LastAccessOrder;
                victimKey = key;
            }
        }
        if (victimKey.empty())
            break; // All remaining entries are protected by the active session.

        const EntryMeta* victim = m_Entries.Find(victimKey);
        if (victim == nullptr)
            break;
        const uint64 victimBytes = victim->SizeBytes;
        std::error_code ec;
        std::filesystem::remove(m_CacheDir / (victimKey + kCacheExtension), ec);
        m_Entries.Erase(victimKey);
        m_TotalBytes = m_TotalBytes >= victimBytes ? (m_TotalBytes - victimBytes) : 0u;
    }
}

bool SessionDiskCache::ReadEntryLocked(
    const std::filesystem::path& path,
    uint64 expectedInputFingerprint,
    std::vector<uint8>& outBytes)
{
    outBytes.clear();
    FILE* fp = std::fopen(path.string().c_str(), "rb");
    if (fp == nullptr)
        return false;

    CacheFileHeader header{};
    if (std::fread(&header, sizeof(header), 1u, fp) != 1u ||
        header.Magic != kCacheMagic ||
        header.Version != kCacheVersion ||
        header.InputFingerprint != expectedInputFingerprint)
    {
        std::fclose(fp);
        return false;
    }

    outBytes.resize(static_cast<std::size_t>(header.PayloadSize));
    if (header.PayloadSize > 0u &&
        std::fread(outBytes.data(), 1u, static_cast<std::size_t>(header.PayloadSize), fp) !=
            static_cast<std::size_t>(header.PayloadSize))
    {
        std::fclose(fp);
        outBytes.clear();
        return false;
    }
    std::fclose(fp);

    const uint64 actualChecksum = Hashing::Fnv1a64(outBytes.data(), outBytes.size());
    if (actualChecksum != header.PayloadChecksum)
    {
        outBytes.clear();
        return false;
    }
    return true;
}

bool SessionDiskCache::WriteEntryAtomicLocked(
    const std::filesystem::path& path,
    uint64 inputFingerprint,
    std::span<const uint8> bytes)
{
    const std::filesystem::path tmpPath = path.string() + ".tmp";
    FILE* fp = std::fopen(tmpPath.string().c_str(), "wb");
    if (fp == nullptr)
        return false;

    CacheFileHeader header{};
    header.InputFingerprint = inputFingerprint;
    header.PayloadChecksum = Hashing::Fnv1a64(bytes.data(), bytes.size());
    header.PayloadSize = static_cast<uint64>(bytes.size());

    bool ok = std::fwrite(&header, sizeof(header), 1u, fp) == 1u;
    if (ok && !bytes.empty())
    {
        ok = std::fwrite(bytes.data(), 1u, bytes.size(), fp) == bytes.size();
    }
    if (std::fclose(fp) != 0)
        ok = false;

    std::error_code ec;
    if (!ok)
    {
        std::filesystem::remove(tmpPath, ec);
        return false;
    }

    std::filesystem::rename(tmpPath, path, ec);
    if (ec)
    {
        std::filesystem::remove(tmpPath, ec);
        return false;
    }
    return true;
}

bool SessionDiskCache::FetchOrBuild(
    std::string_view keyName,
    uint64 inputFingerprint,
    const BuilderFn& builder,
    std::vector<uint8>& outBytes,
    bool* outCacheHit)
{
    if (outCacheHit != nullptr)
        *outCacheHit = false;

    const std::string sanitized = SanitizeKey(keyName);
    std::lock_guard<std::mutex> lock(m_Mutex);
    const std::filesystem::path path = PathForKeyLocked(sanitized);

    if (ReadEntryLocked(path, inputFingerprint, outBytes))
    {
        EntryMeta& meta = m_Entries.GetOrInsert(sanitized);
        meta.LastAccessOrder = m_AccessCounter++;
        meta.TouchedThisSession = true;
        if (outCacheHit != nullptr)
            *outCacheHit = true;
        return true;
    }

    if (!builder || !builder(outBytes))
        return false;

    if (WriteEntryAtomicLocked(path, inputFingerprint, outBytes))
    {
        std::error_code ec;
        const uint64 newSize = static_cast<uint64>(std::filesystem::file_size(path, ec));
        EntryMeta* existing = m_Entries.Find(sanitized);
        if (existing != nullptr)
        {
            m_TotalBytes = m_TotalBytes >= existing->SizeBytes ? (m_TotalBytes - existing->SizeBytes) : 0u;
            existing->SizeBytes = newSize;
            existing->LastAccessOrder = m_AccessCounter++;
            existing->TouchedThisSession = true;
        }
        else
        {
            m_Entries.InsertOrAssign(sanitized, EntryMeta{newSize, m_AccessCounter++, true});
        }
        m_TotalBytes += newSize;
        EvictColdEntriesLocked();
    }
    return true;
}

uint64 SessionDiskCache::EntryCount() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return static_cast<uint64>(m_Entries.Size());
}

uint64 SessionDiskCache::TotalBytes() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_TotalBytes;
}

bool SteadyVerifyGate::IsSteadyVerifyEnabled() noexcept
{
    const int ov = gSteadyVerifyOverride.load(std::memory_order_relaxed);
    if (ov >= 0)
        return ov == 1;
    const char* env = std::getenv("GE_STEADY_VERIFY");
    if (env == nullptr || env[0] == '\0')
        return false;
    return !EqualsIgnoreCase(env, "0") && !EqualsIgnoreCase(env, "false") && !EqualsIgnoreCase(env, "off");
}

void SteadyVerifyGate::SetOverrideForTesting(std::optional<bool> enabled) noexcept
{
    if (!enabled.has_value())
        gSteadyVerifyOverride.store(-1, std::memory_order_relaxed);
    else
        gSteadyVerifyOverride.store(*enabled ? 1 : 0, std::memory_order_relaxed);
}

} // namespace GameEngine::AssetCore
