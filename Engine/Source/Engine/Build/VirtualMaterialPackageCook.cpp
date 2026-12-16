#include "Engine/Build/VirtualMaterialPackageCook.h"

#include "Assets/AssetRegistry.h"
#include "Assets/MaterialAsset.h"
#include "Core/Engine.h"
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
    uint8 raw[GUID::kSize]{};
    if (!guid.IsNull())
        guid.WriteBytes(raw);
    const std::string fallbackKey = fallbackPath.generic_string();
    return PageStreaming::DeriveVirtualMaterialBundleId(
        guid.IsNull() ? std::span<const uint8>{} : std::span<const uint8>{raw},
        fallbackKey);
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

fs::path ResolveProceduralGraphFile(const MaterialDocument& doc, const fs::path& assetRoot,
                                    const AssetRegistry& registry)
{
    if (doc.proceduralMaterialGraph.empty())
        return {};

    const fs::path raw(doc.proceduralMaterialGraph);
    std::error_code ec;
    if (raw.is_absolute() && fs::exists(raw, ec) && !ec)
        return raw;
    if (!assetRoot.empty())
    {
        const fs::path normalized = raw.lexically_normal();
        const std::string gen = normalized.generic_string();
        const fs::path rel = gen.rfind("Assets/", 0u) == 0u ? fs::path(gen.substr(7u)) : normalized;
        if (fs::exists(assetRoot / rel, ec) && !ec)
            return assetRoot / rel;
    }
    const fs::path resolved = registry.ResolveRelativeAssetPath(raw);
    if (!resolved.empty() && fs::exists(resolved, ec) && !ec)
        return resolved;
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

PageStreaming::VirtualMaterialWrapMode ToPageStreamingWrapMode(MaterialVirtualWrapMode wrapMode)
{
    return wrapMode == MaterialVirtualWrapMode::Repeat
               ? PageStreaming::VirtualMaterialWrapMode::Repeat
               : PageStreaming::VirtualMaterialWrapMode::Clamp;
}

bool IsUpToDateStagedBundle(const fs::path& stagedVmat, const fs::path& materialFile,
                            std::span<const fs::path> sourceImages, uint32_t expectedBundleId,
                            PageStreaming::VirtualMaterialWrapMode expectedWrapMode)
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
    if (header.WrapMode != expectedWrapMode)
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

        const fs::path proceduralGraph = ResolveProceduralGraphFile(doc, assetRoot, registry);
        const PageStreaming::VirtualMaterialWrapMode expectedWrapMode =
            ToPageStreamingWrapMode(doc.virtualMaterialWrapMode);
        const fs::path sourceDeps[4]{albedo, normal, orm, proceduralGraph};
        if (IsUpToDateStagedBundle(stagedVmat, entry.sourcePath, sourceDeps, bundleId,
                                   expectedWrapMode))
        {
            ++stats.BundlesReused;
            continue;
        }

        if (!proceduralGraph.empty())
        {
            Engine::Renderer::VirtualMaterialProceduralCookRequest procReq{};
            procReq.BundleId = bundleId;
            procReq.GraphJsonPath = proceduralGraph;
            procReq.OutputVmatPath = stagedVmat;
            procReq.Encoding = PageStreaming::VirtualMaterialEncoding::Bc7Bc5;
            procReq.WrapMode = expectedWrapMode;
            procReq.FallbackToRgba8 = true;
            procReq.JobPool = EngineCore::GetInstance().FindJobSystem();
            procReq.Parallel = true;
            std::string cookErr;
            if (!Engine::Renderer::CookVirtualMaterialBundleFromProceduralGraphFile(procReq, cookErr))
            {
                error = PathToUtf8(entry.outputPath) + ": " + cookErr;
                return false;
            }
            ++stats.BundlesCooked;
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
            cookReq.WrapMode = expectedWrapMode;
            cookReq.FallbackToRgba8 = true;
            cookReq.JobPool = EngineCore::GetInstance().FindJobSystem();
            cookReq.Parallel = true;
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
                "' but neither proceduralMaterialGraph, source albedoMap, nor a pre-cooked .vmat "
                "exists";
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
