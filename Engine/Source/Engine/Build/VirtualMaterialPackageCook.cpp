#include "Engine/Build/VirtualMaterialPackageCook.h"

#include "Assets/AssetRegistry.h"
#include "Assets/MaterialAsset.h"
#include "Engine/Build/AssetCollector.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialAssetCook.h"
#include "FileSystem/SharedFileRead.h"
#include "Logger/Logger.h"
#include "PageStreaming/VirtualMaterial/VirtualMaterialCooker.h"
#include "PageStreaming/VirtualMaterial/VirtualMaterialTypes.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Types/ByteBuffer.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"

#include <cstring>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace GameEngine
{
namespace fs = std::filesystem;
namespace
{

uint32_t NonZeroMaterialBundleId(const GUID& guid, const fs::path& fallbackPath)
{
    if (!guid.IsNull())
    {
        uint8 raw[GUID::kSize]{};
        guid.WriteBytes(raw);
        uint64_t hi = 0u;
        uint64_t lo = 0u;
        std::memcpy(&hi, raw, sizeof(uint64_t));
        std::memcpy(&lo, raw + sizeof(uint64_t), sizeof(uint64_t));
        const uint64_t mixed = hi ^ (lo * 0x9e3779b97f4a7c15ull);
        const uint32_t hashed = static_cast<uint32_t>(mixed ^ (mixed >> 32u));
        return hashed != 0u ? hashed : 1u;
    }

    const std::string key = fallbackPath.generic_string();
    uint64_t hash = 14695981039346656037ull;
    for (unsigned char c : key)
    {
        hash ^= c;
        hash *= 1099511628211ull;
    }
    const uint32_t folded = static_cast<uint32_t>(hash ^ (hash >> 32u));
    return folded != 0u ? folded : 1u;
}

fs::path ResolveAssetRootFromMaterial(const AssetManifestEntry& entry)
{
    if (entry.sourcePath.empty())
        return {};
    fs::path cur = entry.sourcePath.parent_path();
    while (!cur.empty())
    {
        if (cur.filename() == "Assets")
            return cur;
        if (fs::exists(cur / "Assets"))
            return cur / "Assets";
        const fs::path parent = cur.parent_path();
        if (parent == cur)
            break;
        cur = parent;
    }
    return {};
}

fs::path ResolveMaterialTextureFile(const MaterialDocument& doc, const char* slotName,
                                    const fs::path& assetRoot, const AssetManifest& manifest,
                                    const AssetRegistry& registry)
{
    if (const auto texIt = doc.textures.find(slotName);
        texIt != doc.textures.end() && !texIt->second.empty())
    {
        const GUID texGuid(texIt->second);
        if (!texGuid.IsNull())
        {
            if (const AssetManifestEntry* found = manifest.FindByGuid(texGuid);
                found && !found->sourcePath.empty() && fs::exists(found->sourcePath))
            {
                return found->sourcePath;
            }
            AssetMetadata meta{};
            if (registry.TryGetAssetMetadata(texGuid, meta) && !meta.Path.empty())
            {
                const fs::path resolved = registry.ResolveRelativeAssetPath(meta.Path);
                if (!resolved.empty() && fs::exists(resolved))
                    return resolved;
                if (!assetRoot.empty() && fs::exists(assetRoot / meta.Path))
                    return assetRoot / meta.Path;
            }
        }
        const fs::path asRel(texIt->second);
        if (asRel.is_absolute() && fs::exists(asRel))
            return asRel;
        if (!assetRoot.empty() && fs::exists(assetRoot / asRel))
            return assetRoot / asRel;
    }

    if (const auto pathIt = doc.texturePaths.find(slotName);
        pathIt != doc.texturePaths.end() && !pathIt->second.empty())
    {
        const fs::path rel(pathIt->second);
        if (rel.is_absolute() && fs::exists(rel))
            return rel;
        if (!assetRoot.empty() && fs::exists(assetRoot / rel))
            return assetRoot / rel;
        const fs::path resolved = registry.ResolveRelativeAssetPath(rel);
        if (!resolved.empty() && fs::exists(resolved))
            return resolved;
    }

    return {};
}

fs::path ResolveStagedVmatPath(const fs::path& contentRoot, const std::string& virtualBundlePath)
{
    const fs::path raw(virtualBundlePath);
    if (raw.is_absolute())
        return raw;
    std::filesystem::path normalized = raw.lexically_normal();
    const std::string gen = normalized.generic_string();
    if (gen.rfind("Assets/", 0u) == 0u || gen == "Assets")
        return contentRoot / normalized;
    return contentRoot / "Assets" / normalized;
}

bool IsUpToDateStagedBundle(const fs::path& stagedVmat, const fs::path& materialFile,
                            std::span<const fs::path> sourceImages, uint32_t expectedBundleId)
{
    std::error_code ec;
    if (!fs::exists(stagedVmat, ec) || ec)
        return false;

    PageStreaming::VirtualMaterialBundleHeader header{};
    std::string headerErr;
    if (!PageStreaming::ReadVirtualMaterialBundleHeaderFromFile(stagedVmat, header, headerErr))
        return false;
    if (expectedBundleId != 0u && header.BundleId != expectedBundleId)
        return false;

    const fs::file_time_type outTime = fs::last_write_time(stagedVmat, ec);
    if (ec)
        return false;

    if (!materialFile.empty() && fs::exists(materialFile, ec) && !ec)
    {
        const fs::file_time_type matTime = fs::last_write_time(materialFile, ec);
        if (!ec && matTime > outTime)
            return false;
    }
    for (const fs::path& src : sourceImages)
    {
        if (src.empty() || !fs::exists(src, ec) || ec)
            continue;
        const fs::file_time_type srcTime = fs::last_write_time(src, ec);
        if (!ec && srcTime > outTime)
            return false;
    }
    return true;
}

} // namespace

bool StageVirtualMaterialBundleCooks(const fs::path& contentRoot,
                                     const AssetManifest& manifest,
                                     const AssetRegistry& registry,
                                     const std::function<bool()>& cancelRequested,
                                     VirtualMaterialPackageCookStats& stats,
                                     std::string& error)
{
    stats = {};
    error.clear();

    for (const AssetManifestEntry& entry : manifest.entries)
    {
        if (cancelRequested && cancelRequested())
        {
            error = "Virtual material bundle cook cancelled";
            return false;
        }

        const std::string ext = ToLowerAscii(entry.sourcePath.extension().string());
        if (ext != ".material")
            continue;

        ByteBuffer rawBytes;
        if (!ReadFileBytesShared(entry.sourcePath, rawBytes))
        {
            error = "Could not read material '" + PathToUtf8(entry.sourcePath) + "'";
            return false;
        }

        MaterialAsset asset(entry.guid, entry.sourcePath);
        if (!asset.LoadFromData(rawBytes))
        {
            error = "Could not parse material '" + PathToUtf8(entry.sourcePath) + "'";
            return false;
        }

        const MaterialDocument& doc = asset.GetDocument();
        if (doc.virtualMaterialBundle.empty())
            continue;

        ++stats.MaterialsChecked;

        fs::path assetRoot = ResolveAssetRootFromMaterial(entry);
        if (assetRoot.empty())
            assetRoot = registry.GetAssetRoot();

        const fs::path stagedVmat = ResolveStagedVmatPath(contentRoot, doc.virtualMaterialBundle);
        const uint32_t bundleId = doc.virtualMaterialBundleId != 0u
                                      ? doc.virtualMaterialBundleId
                                      : NonZeroMaterialBundleId(entry.guid, entry.outputPath);

        const fs::path albedo =
            ResolveMaterialTextureFile(doc, "albedoMap", assetRoot, manifest, registry);
        const fs::path normal =
            ResolveMaterialTextureFile(doc, "normalMap", assetRoot, manifest, registry);
        fs::path orm = ResolveMaterialTextureFile(doc, "metallicRoughnessMap", assetRoot,
                                                  manifest, registry);
        if (orm.empty())
            orm = ResolveMaterialTextureFile(doc, "roughnessMap", assetRoot, manifest, registry);
        if (orm.empty())
            orm = ResolveMaterialTextureFile(doc, "aoMap", assetRoot, manifest, registry);
        if (orm.empty())
            orm = ResolveMaterialTextureFile(doc, "metallicMap", assetRoot, manifest, registry);

        const fs::path sourceDeps[3]{albedo, normal, orm};
        if (IsUpToDateStagedBundle(stagedVmat, entry.sourcePath, sourceDeps, bundleId))
        {
            ++stats.BundlesReused;
            continue;
        }

        if (!albedo.empty())
        {
            Engine::Renderer::VirtualMaterialFileCookRequest cookReq{};
            cookReq.BundleId = bundleId;
            cookReq.AlbedoPath = albedo;
            cookReq.NormalPath = normal;
            cookReq.OrmPath = orm;
            cookReq.OutputVmatPath = stagedVmat;
            cookReq.Encoding = PageStreaming::VirtualMaterialEncoding::Bc7Bc5;
            cookReq.FallbackToRgba8 = true;
            std::string cookErr;
            if (!Engine::Renderer::CookVirtualMaterialBundleFromFiles(cookReq, cookErr))
            {
                error = PathToUtf8(entry.outputPath) + ": " + cookErr;
                return false;
            }
            ++stats.BundlesCooked;
            continue;
        }

        // Fallback: copy pre-cooked `.vmat` from source asset root when textures are not on disk.
        fs::path existingSourceVmat(doc.virtualMaterialBundle);
        if (existingSourceVmat.is_relative() && !assetRoot.empty())
            existingSourceVmat = assetRoot / existingSourceVmat;
        std::error_code ec;
        if (!existingSourceVmat.empty() && fs::exists(existingSourceVmat, ec) && !ec)
        {
            PageStreaming::VirtualMaterialBundleHeader hdr{};
            std::string hdrErr;
            if (!PageStreaming::ReadVirtualMaterialBundleHeaderFromFile(existingSourceVmat, hdr,
                                                                         hdrErr))
            {
                error = PathToUtf8(existingSourceVmat) + ": " + hdrErr;
                return false;
            }
            fs::create_directories(stagedVmat.parent_path(), ec);
            if (!ec)
            {
                fs::copy_file(existingSourceVmat, stagedVmat, fs::copy_options::overwrite_existing,
                              ec);
            }
            if (ec)
            {
                error = "Could not copy virtual material bundle '" +
                        PathToUtf8(existingSourceVmat) + "': " + ec.message();
                return false;
            }
            ++stats.BundlesReused;
            continue;
        }

        error = PathToUtf8(entry.outputPath) +
                ": references virtualMaterialBundle '" + doc.virtualMaterialBundle +
                "' but neither source albedoMap nor a pre-cooked .vmat exists";
        return false;
    }

    if (stats.BundlesCooked > 0u || stats.BundlesReused > 0u)
    {
        Logger::Log::Info("Build: VirtualMaterial bundles: {} checked, {} cooked, {} reused",
                          stats.MaterialsChecked, stats.BundlesCooked, stats.BundlesReused);
    }
    return true;
}

} // namespace GameEngine
