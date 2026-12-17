#include "Engine/Rendering/VirtualMaterial/VirtualMaterialBatchCook.h"

#include "Assets/AssetRegistry.h"
#include "Assets/MaterialAsset.h"
#include "Core/Engine.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialAssetCook.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialProjectSettings.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialRenderFeature.h"
#include "FileSystem/SharedFileRead.h"
#include "PageStreaming/VirtualMaterial/VirtualMaterialCooker.h"
#include "PageStreaming/VirtualMaterial/VirtualMaterialTypes.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Types/ByteBuffer.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <array>
#include <system_error>

namespace GameEngine::Engine::Renderer
{
namespace
{
namespace fs = std::filesystem;

PageStreaming::VirtualMaterialWrapMode ToPageStreamingWrapMode(MaterialVirtualWrapMode mode)
{
    return mode == MaterialVirtualWrapMode::Repeat ? PageStreaming::VirtualMaterialWrapMode::Repeat
                                                   : PageStreaming::VirtualMaterialWrapMode::Clamp;
}

fs::path ResolveMaterialTextureSlotPath(const MaterialDocument& doc, const char* slotName,
                                        const fs::path& assetRoot, const AssetRegistry& registry)
{
    if (const auto texIt = doc.textures.find(slotName);
        texIt != doc.textures.end() && !texIt->second.empty())
    {
        const GUID texGuid(texIt->second);
        if (!texGuid.IsNull())
        {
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
        const fs::path raw(texIt->second);
        if (raw.is_absolute() && fs::exists(raw))
            return raw;
        if (!assetRoot.empty() && fs::exists(assetRoot / raw))
            return assetRoot / raw;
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

fs::path ResolveProceduralGraphPath(const MaterialDocument& doc, const fs::path& assetRoot,
                                    const AssetRegistry& registry)
{
    if (doc.proceduralMaterialGraph.empty())
        return {};
    const fs::path raw(doc.proceduralMaterialGraph);
    if (raw.is_absolute() && fs::exists(raw))
        return raw;
    const std::string gen = raw.lexically_normal().generic_string();
    const fs::path stripped = gen.rfind("Assets/", 0u) == 0u ? fs::path(gen.substr(7u)) : raw;
    if (!assetRoot.empty() && fs::exists(assetRoot / stripped))
        return assetRoot / stripped;
    const fs::path resolved = registry.ResolveRelativeAssetPath(stripped);
    if (!resolved.empty() && fs::exists(resolved))
        return resolved;
    return {};
}

fs::path ResolveAssetVmatPath(const fs::path& assetRoot, const std::string& bundleRel)
{
    const fs::path raw(bundleRel);
    if (raw.is_absolute())
        return raw;
    const std::string gen = raw.lexically_normal().generic_string();
    if (gen.rfind("Assets/", 0u) == 0u)
        return assetRoot / gen.substr(7u);
    return assetRoot / raw;
}

bool IsBundleUpToDate(const fs::path& vmatPath, const fs::path& materialFile,
                      const std::array<fs::path, 4>& deps, uint32_t expectedBundleId,
                      PageStreaming::VirtualMaterialWrapMode expectedWrap,
                      PageStreaming::VirtualMaterialEncoding expectedEncoding)
{
    std::error_code ec;
    if (!fs::exists(vmatPath, ec) || ec)
        return false;

    PageStreaming::VirtualMaterialBundleHeader hdr{};
    std::string err;
    if (!PageStreaming::ReadVirtualMaterialBundleHeaderFromFile(vmatPath, hdr, err))
        return false;
    if (expectedBundleId != 0u && hdr.BundleId != expectedBundleId)
        return false;
    if (hdr.WrapMode != expectedWrap)
        return false;
    if (expectedEncoding == PageStreaming::VirtualMaterialEncoding::Bc7Bc5 &&
        PageStreaming::IsVirtualMaterialBc7Available() &&
        hdr.Encoding != PageStreaming::VirtualMaterialEncoding::Bc7Bc5)
    {
        return false;
    }

    const fs::file_time_type outTime = fs::last_write_time(vmatPath, ec);
    if (ec)
        return false;

    auto isNewer = [outTime](const fs::path& p) -> bool
    {
        if (p.empty())
            return false;
        std::error_code fec;
        if (!fs::exists(p, fec) || fec)
            return false;
        const fs::file_time_type t = fs::last_write_time(p, fec);
        return !fec && t > outTime;
    };

    if (isNewer(materialFile))
        return false;
    for (const fs::path& dep : deps)
    {
        if (isNewer(dep))
            return false;
    }
    return true;
}

} // namespace

VirtualMaterialBatchCookStats CookProjectVirtualMaterialBundles(
    const fs::path& projectRoot, const AssetRegistry& registry,
    RenderServices* liveRenderServices, bool forceRecook)
{
    VirtualMaterialBatchCookStats stats{};
    if (projectRoot.empty())
        return stats;

    fs::path assetsRoot = projectRoot / "Assets";
    std::error_code ec;
    if (!fs::exists(assetsRoot, ec) || ec)
        assetsRoot = projectRoot;

    const Rendering::VirtualMaterialProjectSettings settings =
        Rendering::VirtualMaterialProjectSettings::Load(projectRoot);
    auto* vmFeature = liveRenderServices
                          ? liveRenderServices->GetFeature<VirtualMaterialRenderFeature>()
                          : nullptr;
    JobSystem::WorkStealingThreadPool* jobPool = EngineCore::GetInstance().FindJobSystem();

    std::vector<fs::path> materialFiles;
    for (fs::recursive_directory_iterator it(
             assetsRoot, fs::directory_options::skip_permission_denied, ec),
         end;
         it != end && !ec; it.increment(ec))
    {
        if (!it->is_regular_file(ec) || ec)
            continue;
        if (ToLowerAscii(it->path().extension().string()) == ".material")
            materialFiles.push_back(it->path());
    }
    std::sort(materialFiles.begin(), materialFiles.end());

    for (const fs::path& matPath : materialFiles)
    {
        ByteBuffer rawBytes;
        if (!ReadFileBytesShared(matPath, rawBytes))
            continue;

        MaterialAsset asset(GUID::Null(), matPath);
        if (!asset.LoadFromData(rawBytes))
            continue;

        const MaterialDocument& doc = asset.GetDocument();
        if (doc.virtualMaterialBundle.empty())
            continue;

        ++stats.MaterialsScanned;
        const fs::path outVmat = ResolveAssetVmatPath(assetsRoot, doc.virtualMaterialBundle);
        const fs::path relMat = fs::relative(matPath, assetsRoot, ec);
        const std::string fallbackKey =
            (!ec && !relMat.empty()) ? relMat.generic_string() : doc.virtualMaterialBundle;
        const uint32_t bundleId = doc.virtualMaterialBundleId != 0u
                                      ? doc.virtualMaterialBundleId
                                      : PageStreaming::DeriveVirtualMaterialBundleId({}, fallbackKey);
        const PageStreaming::VirtualMaterialWrapMode wrapMode =
            ToPageStreamingWrapMode(doc.virtualMaterialWrapMode);

        fs::path albedo = ResolveMaterialTextureSlotPath(doc, "albedoMap", assetsRoot, registry);
        if (albedo.empty())
            albedo = ResolveMaterialTextureSlotPath(doc, "baseColorMap", assetsRoot, registry);
        const fs::path normal =
            ResolveMaterialTextureSlotPath(doc, "normalMap", assetsRoot, registry);
        fs::path orm =
            ResolveMaterialTextureSlotPath(doc, "metallicRoughnessMap", assetsRoot, registry);
        if (orm.empty())
            orm = ResolveMaterialTextureSlotPath(doc, "roughnessMap", assetsRoot, registry);
        if (orm.empty())
            orm = ResolveMaterialTextureSlotPath(doc, "aoMap", assetsRoot, registry);
        if (orm.empty())
            orm = ResolveMaterialTextureSlotPath(doc, "metallicMap", assetsRoot, registry);
        const fs::path procGraph = ResolveProceduralGraphPath(doc, assetsRoot, registry);

        const std::array<fs::path, 4> deps{albedo, normal, orm, procGraph};
        if (!forceRecook &&
            IsBundleUpToDate(outVmat, matPath, deps, bundleId, wrapMode, settings.Encoding))
        {
            ++stats.BundlesReused;
            continue;
        }

        std::string cookErr;
        bool cooked = false;
        if (!procGraph.empty())
        {
            VirtualMaterialProceduralCookRequest req{};
            req.BundleId = bundleId;
            req.GraphJsonPath = procGraph;
            req.OutputVmatPath = outVmat;
            req.Encoding = settings.Encoding;
            req.WrapMode = wrapMode;
            req.FallbackToRgba8 = true;
            req.JobPool = jobPool;
            req.Parallel = true;
            cooked = CookVirtualMaterialBundleFromProceduralGraphFile(req, cookErr);
        }
        else if (!albedo.empty())
        {
            VirtualMaterialFileCookRequest req{};
            req.BundleId = bundleId;
            req.AlbedoPath = albedo;
            req.NormalPath = normal;
            req.OrmPath = orm;
            req.OutputVmatPath = outVmat;
            req.Encoding = settings.Encoding;
            req.WrapMode = wrapMode;
            req.FallbackToRgba8 = true;
            req.JobPool = jobPool;
            req.Parallel = true;
            cooked = CookVirtualMaterialBundleFromFiles(req, cookErr);
        }
        else
        {
            ++stats.BundlesFailed;
            stats.Errors.push_back(PathToUtf8(matPath.filename()) +
                                   ": no procedural graph or albedoMap source to cook");
            continue;
        }

        if (!cooked)
        {
            ++stats.BundlesFailed;
            stats.Errors.push_back(PathToUtf8(matPath.filename()) + ": " + cookErr);
            continue;
        }

        ++stats.BundlesCooked;
        if (vmFeature && vmFeature->ReloadBundleFromFile(outVmat) > 0u)
            ++stats.BundlesReloaded;
    }

    return stats;
}

} // namespace GameEngine::Engine::Renderer
