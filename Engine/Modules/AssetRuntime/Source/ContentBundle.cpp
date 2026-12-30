#include "AssetRuntime/ContentBundle.h"

#include "Types/Sha256.h"

#include <nlohmann/json.hpp>
#include <zlib.h>

#include <algorithm>
#include <array>
#include <cstring>

namespace GameEngine::Assets
{
namespace
{

std::string Sha256Hex(const std::vector<uint8>& data)
{
    const std::string_view view(reinterpret_cast<const char*>(data.data()), data.size());
    const auto digest = Hashing::Sha256(view);
    constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(digest.size() * 2u);
    for (uint8_t b : digest)
    {
        out.push_back(kHex[(b >> 4) & 0x0F]);
        out.push_back(kHex[b & 0x0F]);
    }
    return out;
}

void AppendU32(std::vector<uint8>& dst, uint32 v)
{
    const size_t pos = dst.size();
    dst.resize(pos + 4);
    std::memcpy(dst.data() + pos, &v, 4);
}

bool ReadU32(const std::vector<uint8>& src, size_t& off, uint32& out)
{
    if (off + 4 > src.size())
        return false;
    std::memcpy(&out, src.data() + off, 4);
    off += 4;
    return true;
}

} // namespace

bool ContentBundleCodec::Pack(const BundleManifest& manifest,
                              const std::vector<BundleEntryInput>& entries,
                              std::vector<uint8>& outArchiveBytes,
                              std::string* outError)
{
    outArchiveBytes.clear();

    nlohmann::json meta;
    meta["bundleId"] = manifest.BundleId;
    meta["buildNumber"] = manifest.BuildNumber;
    meta["dependencies"] = manifest.Dependencies;
    nlohmann::json filesMeta = nlohmann::json::array();

    std::vector<uint8> rawPayload;
    for (const auto& entry : entries)
    {
        filesMeta.push_back({{"path", entry.VirtualPath}, {"size", entry.Bytes.size()}});
        rawPayload.insert(rawPayload.end(), entry.Bytes.begin(), entry.Bytes.end());
    }
    meta["entries"] = std::move(filesMeta);
    const std::string metaStr = meta.dump();

    uLongf compBound = compressBound(static_cast<uLong>(rawPayload.size()));
    std::vector<uint8> compressed(static_cast<size_t>(compBound));
    uLongf compLen = compBound;
    if (!rawPayload.empty())
    {
        if (compress2(compressed.data(), &compLen, rawPayload.data(),
                      static_cast<uLong>(rawPayload.size()), Z_DEFAULT_COMPRESSION) != Z_OK)
        {
            if (outError)
                *outError = "zlib compression failed for content bundle.";
            return false;
        }
        compressed.resize(static_cast<size_t>(compLen));
    }
    else
    {
        compressed.clear();
    }

    const std::string digestHex = Sha256Hex(rawPayload);

    AppendU32(outArchiveBytes, kMagic);
    AppendU32(outArchiveBytes, kFormatVersion);
    AppendU32(outArchiveBytes, static_cast<uint32>(metaStr.size()));
    AppendU32(outArchiveBytes, static_cast<uint32>(rawPayload.size()));
    AppendU32(outArchiveBytes, static_cast<uint32>(compressed.size()));
    outArchiveBytes.insert(outArchiveBytes.end(), digestHex.begin(), digestHex.end()); // 64 bytes
    outArchiveBytes.insert(outArchiveBytes.end(), metaStr.begin(), metaStr.end());
    outArchiveBytes.insert(outArchiveBytes.end(), compressed.begin(), compressed.end());
    return true;
}

bool ContentBundleCodec::Unpack(const std::vector<uint8>& archiveBytes,
                                MountedBundle& outBundle,
                                std::string* outError)
{
    size_t off = 0;
    uint32 magic = 0, version = 0, metaLen = 0, rawLen = 0, compLen = 0;
    if (!ReadU32(archiveBytes, off, magic) || !ReadU32(archiveBytes, off, version) ||
        !ReadU32(archiveBytes, off, metaLen) || !ReadU32(archiveBytes, off, rawLen) ||
        !ReadU32(archiveBytes, off, compLen))
    {
        if (outError)
            *outError = "Truncated content bundle header.";
        return false;
    }
    if (magic != kMagic || version != kFormatVersion)
    {
        if (outError)
            *outError = "Invalid content bundle magic or version.";
        return false;
    }
    if (off + 64u + metaLen + compLen != archiveBytes.size())
    {
        if (outError)
            *outError = "Content bundle size mismatch.";
        return false;
    }

    const std::string expectedSha(reinterpret_cast<const char*>(archiveBytes.data() + off), 64u);
    off += 64u;
    const std::string metaStr(reinterpret_cast<const char*>(archiveBytes.data() + off), metaLen);
    off += metaLen;

    std::vector<uint8> rawPayload(rawLen, 0u);
    if (rawLen > 0)
    {
        uLongf destLen = static_cast<uLongf>(rawLen);
        if (uncompress(rawPayload.data(), &destLen, archiveBytes.data() + off, compLen) != Z_OK || destLen != rawLen)
        {
            if (outError)
                *outError = "Content bundle decompression failed.";
            return false;
        }
    }

    const std::string actualSha = Sha256Hex(rawPayload);
    if (actualSha != expectedSha)
    {
        if (outError)
            *outError = "Content bundle SHA-256 verification failed.";
        return false;
    }

    nlohmann::json meta;
    try
    {
        meta = nlohmann::json::parse(metaStr);
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = e.what();
        return false;
    }

    MountedBundle bundle{};
    bundle.Manifest.BundleId = meta.value("bundleId", std::string{});
    bundle.Manifest.BuildNumber = meta.value("buildNumber", uint32{1});
    bundle.PayloadSha256Hex = actualSha;
    if (meta.contains("dependencies") && meta["dependencies"].is_array())
    {
        for (const auto& d : meta["dependencies"])
        {
            if (d.is_string())
                bundle.Manifest.Dependencies.push_back(d.get<std::string>());
        }
    }

    size_t cursor = 0;
    if (meta.contains("entries") && meta["entries"].is_array())
    {
        for (const auto& item : meta["entries"])
        {
            if (!item.is_object())
                continue;
            const std::string path = item.value("path", std::string{});
            const size_t entrySize = item.value("size", size_t{0});
            if (cursor + entrySize > rawPayload.size())
            {
                if (outError)
                    *outError = "Corrupt content bundle entry offset.";
                return false;
            }
            std::vector<uint8> entryBytes(rawPayload.begin() + static_cast<ptrdiff_t>(cursor),
                                          rawPayload.begin() + static_cast<ptrdiff_t>(cursor + entrySize));
            cursor += entrySize;
            bundle.Manifest.EntryPaths.push_back(path);
            bundle.Entries.InsertOrAssign(path, std::move(entryBytes));
        }
    }

    outBundle = std::move(bundle);
    return true;
}

void BundleCrashGuard::BeginStartup(std::string_view bundleId)
{
    int32& strikes = m_Strikes.GetOrInsert(std::string(bundleId));
    ++strikes;
}

void BundleCrashGuard::MarkStartupSucceeded(std::string_view bundleId)
{
    m_Strikes.InsertOrAssign(std::string(bundleId), 0);
}

bool BundleCrashGuard::IsQuarantined(std::string_view bundleId) const
{
    const int32* strikes = m_Strikes.Find(std::string(bundleId));
    return strikes && *strikes >= kStrikeLimit;
}

int32 BundleCrashGuard::StrikeCount(std::string_view bundleId) const
{
    const int32* strikes = m_Strikes.Find(std::string(bundleId));
    return strikes ? *strikes : 0;
}

void BundleCrashGuard::ResetQuarantine(std::string_view bundleId)
{
    m_Strikes.Erase(std::string(bundleId));
}

bool ContentBundleRegistry::Mount(MountedBundle bundle, BundleCrashGuard* crashGuard)
{
    if (crashGuard && crashGuard->IsQuarantined(bundle.Manifest.BundleId))
        return false;

    for (auto& existing : m_Bundles)
    {
        if (existing.Manifest.BundleId == bundle.Manifest.BundleId)
        {
            if (bundle.Manifest.BuildNumber >= existing.Manifest.BuildNumber)
                existing = std::move(bundle);
            return true;
        }
    }
    m_Bundles.push_back(std::move(bundle));
    std::sort(m_Bundles.begin(), m_Bundles.end(), [](const MountedBundle& a, const MountedBundle& b) {
        return a.Manifest.BuildNumber > b.Manifest.BuildNumber;
    });
    return true;
}

void ContentBundleRegistry::Unmount(std::string_view bundleId)
{
    std::erase_if(m_Bundles, [bundleId](const MountedBundle& b) { return b.Manifest.BundleId == bundleId; });
}

const std::vector<uint8>* ContentBundleRegistry::ResolveAsset(std::string_view virtualPath) const
{
    for (const auto& bundle : m_Bundles)
    {
        if (const auto* bytes = bundle.Entries.Find(std::string(virtualPath)))
            return bytes;
    }
    return nullptr;
}

bool ContentBundleRegistry::AreDependenciesSatisfied(std::string_view bundleId) const
{
    const MountedBundle* target = nullptr;
    for (const auto& b : m_Bundles)
    {
        if (b.Manifest.BundleId == bundleId)
        {
            target = &b;
            break;
        }
    }
    if (!target)
        return false;

    for (const auto& dep : target->Manifest.Dependencies)
    {
        bool found = false;
        for (const auto& b : m_Bundles)
        {
            if (b.Manifest.BundleId == dep)
            {
                found = true;
                break;
            }
        }
        if (!found)
            return false;
    }
    return true;
}

} // namespace GameEngine::Assets
