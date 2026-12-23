#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include "FileSystem/FileSystem.h"
#include "Rendering/Common/Utils.h"
#include "Rendering/Core/Device.h"
#include "Types/Fnv1a.h"
#include "Types/StringUtils.h"
#include "Types/Types.h"
#include "Rendering/Materials/Shader/ShaderMetaJson.h"
#include "Rendering/ShaderCache/ShaderMetaBinary.h"
#include "Rendering/ShaderCache/ShaderPackageContainer.h"

#include <atomic>
#include <fstream>
#include <mutex>
#include <shared_mutex>
#include <span>
#include <string_view>
#include <utility>
#include <nlohmann/json.hpp>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/stat.h>
#endif

namespace GameEngine::Rendering
{
namespace
{
bool WriteAll(std::ofstream& out, const void* src, size_t size, std::string* outError)
{
    out.write(reinterpret_cast<const char*>(src), static_cast<std::streamsize>(size));
    if (!out.good())
    {
        if (outError)
            *outError = "Failed writing shaderpkg";
        return false;
    }
    return true;
}

bool EndsWith(const std::string& text, std::string_view suffix)
{
    return text.size() > suffix.size() && text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

ShaderPackageRebuildActionFunc s_ShaderPackageRebuildAction = nullptr;

// The reader's reason, followed by what to rebuild when the package is of another
// format version and the host can say which rebuild applies to this name.
std::string DescribeReadFailure(std::string reason, ShaderPackageReadResult result, const char* packageName)
{
    if (result == ShaderPackageReadResult::UnsupportedVersion && s_ShaderPackageRebuildAction)
        reason += " " + s_ShaderPackageRebuildAction(packageName);
    return reason;
}

struct FileStamp
{
    int64_t MtimeSec = 0;
    int64_t MtimeNsec = 0;
    uint64_t Size = 0;

    bool operator==(const FileStamp&) const = default;
};

bool TryStatFile(const std::string& path, FileStamp& out)
{
#ifdef _WIN32
    WIN32_FILE_ATTRIBUTE_DATA data{};
    const std::filesystem::path nativePath(path);
    if (!GetFileAttributesExW(nativePath.c_str(), GetFileExInfoStandard, &data))
        return false;
    if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
        return false;
    const uint64_t ticks = (static_cast<uint64_t>(data.ftLastWriteTime.dwHighDateTime) << 32) |
                           static_cast<uint64_t>(data.ftLastWriteTime.dwLowDateTime);
    out.MtimeSec = static_cast<int64_t>(ticks / 10000000ull);
    out.MtimeNsec = static_cast<int64_t>((ticks % 10000000ull) * 100ull);
    out.Size = (static_cast<uint64_t>(data.nFileSizeHigh) << 32) | static_cast<uint64_t>(data.nFileSizeLow);
    return true;
#else
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode))
        return false;
#if defined(__APPLE__)
    out.MtimeSec = static_cast<int64_t>(st.st_mtimespec.tv_sec);
    out.MtimeNsec = static_cast<int64_t>(st.st_mtimespec.tv_nsec);
#else
    out.MtimeSec = static_cast<int64_t>(st.st_mtim.tv_sec);
    out.MtimeNsec = static_cast<int64_t>(st.st_mtim.tv_nsec);
#endif
    out.Size = static_cast<uint64_t>(st.st_size);
    return true;
#endif
}

std::string NormalizePackagePath(const std::filesystem::path& path)
{
    std::error_code ec;
    const std::filesystem::path absolutePath = std::filesystem::absolute(path, ec);
    return (ec ? path : absolutePath).lexically_normal().string();
}

struct PackageCacheKey
{
    std::string NormalizedPath;
    ShaderSourceKind Kind = ShaderSourceKind::SpirV;

    bool operator==(const PackageCacheKey&) const = default;
};

struct PackageCacheKeyHash
{
    size_t operator()(const PackageCacheKey& key) const noexcept
    {
        return static_cast<size_t>(Hashing::HashCombine(
            Hashing::Fnv1a64(std::string_view(key.NormalizedPath)), static_cast<uint64_t>(key.Kind)));
    }
};

struct CachedResolvedPath
{
    std::string ResolvedPath;
    Utils::ShaderPathResolverFunc Resolver = nullptr;
};

struct CachedShaderPackage
{
    std::shared_ptr<const ShaderPackage> Package;
    FileStamp Stamp{};
};

// Thread-safe in-memory cache of resolved .shaderpkg paths and parsed packages.
// Validated against file mtime and size on every lookup, and invalidated explicitly
// on hot-reload, resolver/loader changes, and SaveShaderPkg.
struct ShaderPackageCacheState
{
    mutable std::shared_mutex Mutex;
    FastHashMap<std::string, CachedResolvedPath> PathCache;
    FastHashMap<PackageCacheKey, CachedShaderPackage, PackageCacheKeyHash> PackageCache;

    std::atomic<uint64_t> PackageHits{0};
    std::atomic<uint64_t> PackageMisses{0};
    std::atomic<uint64_t> PathHits{0};
    std::atomic<uint64_t> PathMisses{0};
    std::atomic<uint64_t> DiskReads{0};
    std::atomic<uint64_t> Evictions{0};

    static ShaderPackageCacheState& Get()
    {
        static ShaderPackageCacheState instance;
        return instance;
    }
};

std::string ResolveShaderPkgPathUncached(const std::string& pathOrName, FileStamp& outStamp, bool& outHasStamp)
{
    namespace fs = std::filesystem;
    outHasStamp = false;
    if (pathOrName.empty())
        return {};

    fs::path in(pathOrName);

    // Absolute paths bypass the resolver entirely.
    if (in.is_absolute())
    {
        std::string candidate = in.string();
        if (TryStatFile(candidate, outStamp))
        {
            outHasStamp = true;
            return candidate;
        }
        if (in.extension().empty())
        {
            in.replace_extension(".shaderpkg");
            candidate = in.string();
            if (TryStatFile(candidate, outStamp))
            {
                outHasStamp = true;
                return candidate;
            }
        }
        return {};
    }

    // Ensure the extension is present before handing off to the resolver.
    if (in.extension().empty())
        in.replace_extension(".shaderpkg");

    // Use the existing shader resolver (GE_SHADERS_DIR / exe-dir staging / etc).
    // With no resolver installed (headless tests, standalone tools) nobody can look,
    // so fall back to the name as a working-dir-relative file — tests run from the
    // build root with staged Shaders/. A configured resolver that finds nothing still
    // returns empty: the fallback must not invent new resolution behavior in production.
    if (!Utils::HasShaderPathResolver())
    {
        std::string candidate = in.string();
        if (TryStatFile(candidate, outStamp))
        {
            outHasStamp = true;
            return candidate;
        }
        return {};
    }

    const std::string resolved = Utils::ResolveShaderPath(in.string().c_str());
    if (!resolved.empty())
    {
        outHasStamp = TryStatFile(resolved, outStamp);
        return resolved;
    }
    return {};
}

bool ResolveShaderPkgPathWithStamp(const std::string& pathOrName, std::string& outResolved, FileStamp& outStamp)
{
    outResolved.clear();
    if (pathOrName.empty())
        return false;

    ShaderPackageCacheState& cache = ShaderPackageCacheState::Get();
    const Utils::ShaderPathResolverFunc currentResolver = Utils::GetShaderPathResolver();

    std::string cachedCandidate;
    {
        std::shared_lock lock(cache.Mutex);
        if (const auto it = cache.PathCache.find(pathOrName);
            it != cache.PathCache.end() && it->second.Resolver == currentResolver)
        {
            cachedCandidate = it->second.ResolvedPath;
        }
    }

    if (!cachedCandidate.empty())
    {
        if (TryStatFile(cachedCandidate, outStamp))
        {
            cache.PathHits.fetch_add(1, std::memory_order_relaxed);
            outResolved = std::move(cachedCandidate);
            return true;
        }
        // The previously resolved file disappeared; evict the stale path entry and re-resolve.
        std::unique_lock lock(cache.Mutex);
        cache.PathCache.erase(pathOrName);
        cache.Evictions.fetch_add(1, std::memory_order_relaxed);
    }

    cache.PathMisses.fetch_add(1, std::memory_order_relaxed);
    bool hasStamp = false;
    std::string resolved = ResolveShaderPkgPathUncached(pathOrName, outStamp, hasStamp);
    if (resolved.empty())
        return false;

    // Cache non-empty resolved paths when we have a resolver or an absolute path;
    // working-directory-relative fallbacks are still cached by normalized absolute path.
    if (hasStamp)
    {
        const bool isRelativeWithoutResolver =
            !currentResolver && !std::filesystem::path(pathOrName).is_absolute();
        if (!isRelativeWithoutResolver)
        {
            std::unique_lock lock(cache.Mutex);
            cache.PathCache.insert_or_assign(pathOrName, CachedResolvedPath{resolved, currentResolver});
        }
    }
    outResolved = std::move(resolved);
    return true;
}

std::shared_ptr<const ShaderPackage> LoadShaderPkgFromResolved(const std::string& resolved,
                                                               const FileStamp& stamp,
                                                               bool hasStamp,
                                                               ShaderSourceKind kind,
                                                               ShaderPackageReadResult* outReadResult,
                                                               std::string* outReason)
{
    if (outReadResult)
        *outReadResult = ShaderPackageReadResult::Read;

    ShaderPackageCacheState& cache = ShaderPackageCacheState::Get();
    const PackageCacheKey key{NormalizePackagePath(resolved), kind};

    if (hasStamp)
    {
        std::shared_lock lock(cache.Mutex);
        if (const auto it = cache.PackageCache.find(key); it != cache.PackageCache.end())
        {
            if (it->second.Stamp == stamp)
            {
                cache.PackageHits.fetch_add(1, std::memory_order_relaxed);
                return it->second.Package;
            }
            cache.Evictions.fetch_add(1, std::memory_order_relaxed);
        }
    }

    cache.PackageMisses.fetch_add(1, std::memory_order_relaxed);
    cache.DiskReads.fetch_add(1, std::memory_order_relaxed);

    const std::vector<uint8_t> fileBytes = Utils::ReadFile(resolved);
    if (fileBytes.empty())
    {
        if (outReason)
            *outReason = "Failed to read shaderpkg: " + resolved;
        if (outReadResult)
            *outReadResult = ShaderPackageReadResult::Malformed;
        return nullptr;
    }

    auto parsed = std::make_shared<ShaderPackage>();
    std::string reason;
    const ShaderPackageReadResult result = ParseShaderPkgFromBytes(fileBytes, kind, *parsed, &reason);
    if (outReadResult)
        *outReadResult = result;
    if (result != ShaderPackageReadResult::Read)
    {
        if (outReason)
            *outReason = std::move(reason);
        return nullptr;
    }

    if (hasStamp)
    {
        std::unique_lock lock(cache.Mutex);
        cache.PackageCache.insert_or_assign(key, CachedShaderPackage{parsed, stamp});
    }
    return parsed;
}
} // namespace

std::string BuildShaderCacheInfoJson(const ShaderCacheInfo& info)
{
    try
    {
        nlohmann::json j = nlohmann::json::object();
        j["version"] = 1;
        nlohmann::json inc = nlohmann::json::array();
        for (const auto& i : info.includes)
        {
            nlohmann::json e = nlohmann::json::object();
            e["path"] = i.path;
            e["hash64"] = i.hash64;
            inc.push_back(std::move(e));
        }
        j["includes"] = std::move(inc);
        return j.dump();
    }
    catch (...)
    {
        return {};
    }
}

bool ParseShaderCacheInfoJson(const std::string& jsonText, ShaderCacheInfo& out, std::string* outError)
{
    out = ShaderCacheInfo{};
    try
    {
        const nlohmann::json j = nlohmann::json::parse(jsonText);
        if (!j.is_object())
        {
            if (outError)
                *outError = "cache-info is not a JSON object";
            return false;
        }

        if (j.contains("includes") && j["includes"].is_array())
        {
            for (const auto& e : j["includes"])
            {
                if (!e.is_object())
                    continue;
                ShaderCacheInfo::Include inc{};
                if (e.contains("path") && e["path"].is_string())
                    inc.path = e["path"].get<std::string>();
                if (e.contains("hash64") && e["hash64"].is_number_unsigned())
                    inc.hash64 = e["hash64"].get<uint64_t>();
                if (!inc.path.empty())
                    out.includes.push_back(std::move(inc));
            }
        }
        return true;
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = e.what();
        return false;
    }
}

ShaderPackageReadResult ParseShaderPkgFromBytes(const std::vector<uint8_t>& bytes,
                                                ShaderSourceKind kind,
                                                ShaderPackage& out,
                                                std::string* outError)
{
    out = ShaderPackage{};
    std::unordered_map<std::string, std::vector<uint8_t>> wgslBytes;

    auto fail = [&](const std::string& msg) {
        if (outError)
            *outError = msg;
        return ShaderPackageReadResult::Malformed;
    };

    std::vector<ShaderPackageChunkView> chunks;
    const ShaderPackageReadResult containerResult = ReadShaderPackageContainer(bytes, chunks, outError);
    if (containerResult != ShaderPackageReadResult::Read)
        return containerResult;

    bool foundMeta = false;
    for (const ShaderPackageChunkView& chunk : chunks)
    {
        const std::string nm = ToLowerAscii(chunk.Name);
        const uint8_t* p = chunk.Bytes.data();
        const size_t n = chunk.Bytes.size();

        if (nm == kShaderPackageMetaChunk)
        {
            std::string metaErr;
            if (!DecodeShaderMetaBinary(p, n, out.meta, &metaErr))
                return fail("Failed to decode meta-bin in shaderpkg: " + metaErr);
            foundMeta = true;
        }
        else if (nm == kShaderPackageCacheInfoChunk)
        {
            out.cacheInfoJson = std::string(reinterpret_cast<const char*>(p), reinterpret_cast<const char*>(p) + n);
        }
        else if (EndsWith(nm, kShaderPackageSpirvSuffix))
        {
            const std::string stage = nm.substr(0, nm.size() - kShaderPackageSpirvSuffix.size());
            out.stageBytes[stage] = std::vector<uint8_t>(p, p + n);
        }
        else if (EndsWith(nm, kShaderPackageWgslSuffix))
        {
            const std::string stage = nm.substr(0, nm.size() - kShaderPackageWgslSuffix.size());
            out.wgslStages.insert(stage);
            if (kind == ShaderSourceKind::Wgsl)
                wgslBytes[stage] = std::vector<uint8_t>(p, p + n);
        }
    }

    if (!foundMeta)
        return fail("shaderpkg missing meta-bin chunk");

    // Per-stage, not wholesale: a stage the cook produced WGSL for is served as
    // WGSL, one it did not keeps its SPIR-V so the failure is the backend's
    // named ingestion error rather than a missing stage.
    for (auto& kv : wgslBytes)
        out.stageBytes[kv.first] = std::move(kv.second);

    out.version = kShaderPackageVersion;
    return ShaderPackageReadResult::Read;
}

std::string ResolveShaderPkgPath(const std::string& pathOrName)
{
    std::string resolved;
    FileStamp stamp{};
    if (!ResolveShaderPkgPathWithStamp(pathOrName, resolved, stamp))
        return {};
    return resolved;
}

void InvalidateShaderPackageCache()
{
    ShaderPackageCacheState& cache = ShaderPackageCacheState::Get();
    std::unique_lock lock(cache.Mutex);
    cache.PathCache.clear();
    cache.PackageCache.clear();
}

void InvalidateShaderPackageCacheForPath(const std::filesystem::path& path)
{
    if (path.empty())
        return;
    const std::string normalized = NormalizePackagePath(path);
    ShaderPackageCacheState& cache = ShaderPackageCacheState::Get();
    std::unique_lock lock(cache.Mutex);
    for (const ShaderSourceKind kind : {ShaderSourceKind::SpirV, ShaderSourceKind::Wgsl})
        cache.PackageCache.erase(PackageCacheKey{normalized, kind});
}

ShaderPackageCacheStats GetShaderPackageCacheStats()
{
    ShaderPackageCacheState& cache = ShaderPackageCacheState::Get();
    ShaderPackageCacheStats stats{};
    stats.PackageHits = cache.PackageHits.load(std::memory_order_relaxed);
    stats.PackageMisses = cache.PackageMisses.load(std::memory_order_relaxed);
    stats.PathHits = cache.PathHits.load(std::memory_order_relaxed);
    stats.PathMisses = cache.PathMisses.load(std::memory_order_relaxed);
    stats.DiskReads = cache.DiskReads.load(std::memory_order_relaxed);
    stats.Evictions = cache.Evictions.load(std::memory_order_relaxed);
    std::shared_lock lock(cache.Mutex);
    stats.CachedPackages = cache.PackageCache.size();
    stats.CachedPaths = cache.PathCache.size();
    return stats;
}

void ResetShaderPackageCacheStats()
{
    ShaderPackageCacheState& cache = ShaderPackageCacheState::Get();
    cache.PackageHits.store(0, std::memory_order_relaxed);
    cache.PackageMisses.store(0, std::memory_order_relaxed);
    cache.PathHits.store(0, std::memory_order_relaxed);
    cache.PathMisses.store(0, std::memory_order_relaxed);
    cache.DiskReads.store(0, std::memory_order_relaxed);
    cache.Evictions.store(0, std::memory_order_relaxed);
}

ShaderPackageRebuildActionFunc GetShaderPackageRebuildAction()
{
    return s_ShaderPackageRebuildAction;
}

void SetShaderPackageRebuildAction(ShaderPackageRebuildActionFunc action)
{
    s_ShaderPackageRebuildAction = action;
}

namespace
{
std::mutex s_PrecompiledShaderFilesMutex;
PrecompiledShaderFiles s_PrecompiledShaderFiles;
} // namespace

void SetPrecompiledShaderFiles(PrecompiledShaderFiles files)
{
    std::lock_guard lock(s_PrecompiledShaderFilesMutex);
    s_PrecompiledShaderFiles = std::move(files);
}

PrecompiledShaderFiles GetPrecompiledShaderFiles()
{
    std::lock_guard lock(s_PrecompiledShaderFilesMutex);
    return s_PrecompiledShaderFiles;
}

std::shared_ptr<const ShaderPackage> LoadShaderPkgShared(const std::string& pathOrName,
                                                         ShaderSourceKind kind,
                                                         std::string* outError)
{
    std::string resolved;
    FileStamp stamp{};
    if (!ResolveShaderPkgPathWithStamp(pathOrName, resolved, stamp))
    {
        if (outError)
            *outError = "ResolveShaderPkgPath failed for: " + pathOrName;
        return nullptr;
    }

    ShaderPackageReadResult result = ShaderPackageReadResult::Read;
    std::string reason;
    auto package = LoadShaderPkgFromResolved(resolved, stamp, /*hasStamp=*/true, kind, &result, &reason);
    if (package)
        return package;
    if (outError)
        *outError = DescribeReadFailure(std::move(reason), result, pathOrName.c_str());
    return nullptr;
}

bool LoadShaderPkg(const std::string& pathOrName,
                   ShaderSourceKind kind,
                   ShaderPackage& out,
                   std::string* outError)
{
    const std::shared_ptr<const ShaderPackage> package = LoadShaderPkgShared(pathOrName, kind, outError);
    if (!package)
        return false;
    out = *package;
    return true;
}

std::vector<uint8_t> LoadComputeStageBytes(const char* pkgPath,
                                           ShaderSourceKind kind,
                                           std::vector<uint8_t> (*loader)(const char* name),
                                           std::string* outError)
{
    try
    {
        if (!pkgPath || !pkgPath[0])
        {
            if (outError)
                *outError = "shader package '' was not found";
            return {};
        }

        // Route default and host-standard loads through the in-memory .shaderpkg cache
        // whenever the package resolves to a file on disk. Custom injected loaders
        // (tests, virtual/in-memory blobs) keep their direct byte-loading path.
        const bool canUseDiskCache = (loader == nullptr || loader == Utils::GetShaderFileLoader());
        if (canUseDiskCache)
        {
            std::string resolved;
            FileStamp stamp{};
            if (ResolveShaderPkgPathWithStamp(pkgPath, resolved, stamp))
            {
                ShaderPackageReadResult result = ShaderPackageReadResult::Read;
                std::string reason;
                const std::shared_ptr<const ShaderPackage> pkg =
                    LoadShaderPkgFromResolved(resolved, stamp, /*hasStamp=*/true, kind, &result, &reason);
                if (!pkg)
                {
                    if (outError)
                        *outError = "parse failed: " + DescribeReadFailure(std::move(reason), result, pkgPath);
                    return {};
                }
                const auto it = pkg->stageBytes.find("cs");
                if (it == pkg->stageBytes.end())
                {
                    if (outError)
                        *outError = "package has no compute ('cs') stage";
                    return {};
                }
                return it->second;
            }
        }

        const std::vector<uint8_t> pkgBytes =
            loader ? loader(pkgPath) : Utils::LoadShaderFile(pkgPath);
        if (pkgBytes.empty())
        {
            if (outError)
                *outError = std::string("shader package '") + pkgPath + "' was not found: the shader packages are "
                            "not staged for this program, or the shader path resolver finds none";
            return {};
        }
        ShaderPackage pkg{};
        std::string err;
        const ShaderPackageReadResult result = ParseShaderPkgFromBytes(pkgBytes, kind, pkg, &err);
        if (result != ShaderPackageReadResult::Read)
        {
            if (outError)
                *outError = "parse failed: " + DescribeReadFailure(std::move(err), result, pkgPath);
            return {};
        }
        auto it = pkg.stageBytes.find("cs");
        if (it == pkg.stageBytes.end())
        {
            if (outError)
                *outError = "package has no compute ('cs') stage";
            return {};
        }
        return it->second;
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = e.what();
        return {};
    }
}

bool ShaderPackageResolves(const char* pkgPath)
{
    return Utils::HasShaderPathResolver() && !Utils::ResolveShaderPath(pkgPath).empty();
}

bool SaveShaderPkg(const std::filesystem::path& outPath,
                   const ShaderMeta& meta,
                   const std::unordered_map<std::string, std::vector<uint8_t>>& stageSpvBytes,
                   const std::optional<std::string>& cacheInfoJson,
                   std::string* outError,
                   const std::unordered_map<std::string, std::vector<uint8_t>>& stageWgslBytes)
{
    namespace fs = std::filesystem;

    std::error_code ec;
    fs::create_directories(outPath.parent_path(), ec);

    std::vector<uint8_t> metaBytes;
    if (!EncodeShaderMetaBinary(meta, metaBytes, outError))
        return false;

    std::vector<ShaderPackageChunkSource> chunks;
    chunks.reserve(2 + stageSpvBytes.size() + stageWgslBytes.size());
    chunks.push_back({std::string(kShaderPackageMetaChunk), metaBytes});
    if (cacheInfoJson.has_value())
        chunks.push_back({std::string(kShaderPackageCacheInfoChunk),
                          std::span(reinterpret_cast<const uint8_t*>(cacheInfoJson->data()), cacheInfoJson->size())});
    for (const auto& kv : stageSpvBytes)
        chunks.push_back({ToLowerAscii(kv.first) + std::string(kShaderPackageSpirvSuffix), kv.second});
    for (const auto& kv : stageWgslBytes)
        chunks.push_back({ToLowerAscii(kv.first) + std::string(kShaderPackageWgslSuffix), kv.second});

    std::vector<uint8_t> container;
    if (!WriteShaderPackageContainer(chunks, container, outError))
        return false;

    // Stage each writer separately: content-derived cache keys can make
    // concurrent compiles target the same destination. FileSystem owns the
    // temporary name and publication; readers validate the complete container
    // before consuming any payload.
    const fs::path tmp = FileSystem::MakeTemporarySiblingPath(outPath);

    std::ofstream out(tmp, std::ios::binary);
    if (!out.is_open())
    {
        if (outError)
            *outError = "Failed to open shaderpkg for write: " + tmp.string();
        return false;
    }

    if (!WriteAll(out, container.data(), container.size(), outError))
        return false;

    out.flush();
    if (!out.good())
    {
        if (outError)
            *outError = "Failed writing shaderpkg: " + tmp.string();
        return false;
    }
    out.close();

    if (!FileSystem::PublishFile(tmp, outPath))
    {
        // Content-derived keys mean any existing same-key file is a
        // content-equivalent winner written by a concurrent caller. On Windows
        // the replace fails with a sharing violation while a reader holds the
        // pkg open (ifstream opens without FILE_SHARE_DELETE) — that must not
        // convert a successful compile into a build failure.
        ec.clear();
        if (fs::exists(outPath, ec) && !ec)
        {
            InvalidateShaderPackageCacheForPath(outPath);
            return true;
        }
        if (outError)
            *outError = "Failed to finalize shaderpkg: " + outPath.string();
        return false;
    }

    InvalidateShaderPackageCacheForPath(outPath);
    return true;
}
} // namespace GameEngine::Rendering

