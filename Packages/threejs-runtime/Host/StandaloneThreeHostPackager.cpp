#include "StandaloneThreeHostPackager.h"

#include "Types/FlatSet.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <fstream>
#include <utility>

namespace GameEngine::ThreeJsRuntime
{
namespace
{

bool IsRuntimeLibraryFile(const std::filesystem::path& filePath)
{
    const std::string extension = LowerCaseExtension(filePath);
    if (extension == ".dll" || extension == ".dylib" || extension == ".so")
        return true;
    const std::string fileName = ToLowerAscii(PathToUtf8(filePath.filename()));
    return fileName.find(".so.") != std::string::npos;
}

bool CopyRegularFileChecked(const std::filesystem::path& sourcePath,
                            const std::filesystem::path& destinationPath,
                            std::string& outError)
{
    std::error_code fsError;
    std::filesystem::create_directories(destinationPath.parent_path(), fsError);
    if (fsError)
    {
        outError = "Failed to create directory '" + PathToUtf8(destinationPath.parent_path()) +
                   "': " + fsError.message();
        return false;
    }
    std::filesystem::copy_file(sourcePath, destinationPath, std::filesystem::copy_options::overwrite_existing, fsError);
    if (fsError)
    {
        outError = "Failed to copy '" + PathToUtf8(sourcePath) + "' to '" + PathToUtf8(destinationPath) +
                   "': " + fsError.message();
        return false;
    }
    return true;
}

bool CollectBundleAssets(const std::filesystem::path& canonicalBundleDir,
                         const std::string& entryRelativePath,
                         const std::vector<std::string>& explicitAssets,
                         std::vector<std::string>& outAssets,
                         std::string& outError)
{
    outAssets.clear();
    FlatSet<std::string> seenPaths;
    const std::string manifestName(StandaloneHostManifest::kDefaultManifestFileName);

    if (!explicitAssets.empty())
    {
        for (const std::string& assetPath : explicitAssets)
        {
            if (!IsSafeBundleRelativePath(assetPath))
            {
                outError = "Asset path is unsafe or escapes the bundle root: '" + assetPath + "'.";
                return false;
            }
            if (assetPath == entryRelativePath || assetPath == manifestName)
                continue;
            if (seenPaths.Insert(assetPath))
                outAssets.push_back(assetPath);
        }
        std::sort(outAssets.begin(), outAssets.end());
        return true;
    }

    std::error_code fsError;
    std::filesystem::recursive_directory_iterator iter(
        canonicalBundleDir, std::filesystem::directory_options::skip_permission_denied, fsError);
    if (fsError)
    {
        outError = "Failed to scan bundle directory '" + PathToUtf8(canonicalBundleDir) + "': " + fsError.message();
        return false;
    }

    for (; iter != std::filesystem::recursive_directory_iterator{}; iter.increment(fsError))
    {
        if (fsError)
        {
            outError = "Failed while scanning bundle directory: " + fsError.message();
            return false;
        }
        std::error_code entryError;
        if (!iter->is_regular_file(entryError) || entryError)
            continue;

        const std::filesystem::path relativePath = RelativePathUnderRoot(iter->path(), canonicalBundleDir);
        if (relativePath.empty())
            continue;
        const std::string genericRelative = PathToUtf8(relativePath);
        if (genericRelative == entryRelativePath || genericRelative == manifestName)
            continue;
        if (!IsSafeBundleRelativePath(genericRelative))
        {
            outError = "Discovered bundle asset has an unsafe relative path: '" + genericRelative + "'.";
            return false;
        }
        if (seenPaths.Insert(genericRelative))
            outAssets.push_back(genericRelative);
    }

    std::sort(outAssets.begin(), outAssets.end());
    return true;
}

} // namespace

bool StageStandaloneThreeHostPackage(const StandaloneThreeHostPackageRequest& request,
                                     StandaloneThreeHostPackageResult& outResult,
                                     std::string& outError)
{
    outError.clear();
    outResult = {};

    if (!IsSafeBundleRelativePath(request.EntryRelativePath))
    {
        outError = "Entry relative path is unsafe: '" + request.EntryRelativePath + "'.";
        return false;
    }
    if (request.Width < StandaloneHostOptions::kMinViewportDimension ||
        request.Width > StandaloneHostOptions::kMaxViewportDimension ||
        request.Height < StandaloneHostOptions::kMinViewportDimension ||
        request.Height > StandaloneHostOptions::kMaxViewportDimension)
    {
        outError = "Package viewport dimensions are out of supported range.";
        return false;
    }
    if (request.OutputDir.empty())
    {
        outError = "Package output directory must not be empty.";
        return false;
    }

    std::error_code fsError;
    if (!std::filesystem::is_directory(request.BundleDir, fsError) || fsError)
    {
        outError = "Bundle directory does not exist: '" + PathToUtf8(request.BundleDir) + "'.";
        return false;
    }
    if (!std::filesystem::is_regular_file(request.HostExecutable, fsError) || fsError)
    {
        outError = "Native host executable does not exist: '" + PathToUtf8(request.HostExecutable) + "'.";
        return false;
    }

    const std::filesystem::path canonicalBundleDir = std::filesystem::weakly_canonical(request.BundleDir, fsError);
    if (fsError)
    {
        outError = "Failed to resolve bundle directory: " + fsError.message();
        return false;
    }
    const std::filesystem::path canonicalOutputDir = std::filesystem::weakly_canonical(request.OutputDir, fsError);
    if (fsError)
    {
        outError = "Failed to resolve output directory: " + fsError.message();
        return false;
    }
    if (canonicalOutputDir == canonicalBundleDir ||
        !RelativePathUnderRoot(canonicalOutputDir, canonicalBundleDir).empty())
    {
        outError = "Package output directory must be outside the source bundle directory.";
        return false;
    }

    std::vector<std::string> assets;
    if (!CollectBundleAssets(canonicalBundleDir, request.EntryRelativePath, request.AssetRelativePaths, assets, outError))
        return false;

    StandaloneHostManifest manifest{};
    manifest.SchemaVersion = StandaloneHostManifest::kSupportedSchemaVersion;
    manifest.Title = request.Title;
    manifest.Entry = request.EntryRelativePath;
    manifest.DefaultRenderer = request.DefaultRenderer;
    manifest.Width = request.Width;
    manifest.Height = request.Height;
    manifest.Assets = assets;
    manifest.PathTracing = request.PathTracing;

    if (!ValidateStandaloneHostManifestFiles(canonicalBundleDir, manifest, outError))
        return false;

    const std::filesystem::path stagedBundleDir = canonicalOutputDir / "bundle";
    const std::filesystem::path stagedHostPath = canonicalOutputDir / request.HostExecutable.filename();
    const std::filesystem::path manifestPath = stagedBundleDir / PathFromUtf8(StandaloneHostManifest::kDefaultManifestFileName);

    std::filesystem::create_directories(stagedBundleDir, fsError);
    if (fsError)
    {
        outError = "Failed to create staged bundle directory '" + PathToUtf8(stagedBundleDir) +
                   "': " + fsError.message();
        return false;
    }

    if (!CopyRegularFileChecked(request.HostExecutable, stagedHostPath, outError))
        return false;

    // Preserve executable permission bits on POSIX hosts.
    const std::filesystem::file_status hostStatus = std::filesystem::status(request.HostExecutable, fsError);
    if (!fsError)
    {
        std::filesystem::permissions(stagedHostPath, hostStatus.permissions(),
                                     std::filesystem::perm_options::replace, fsError);
        fsError.clear();
    }

    size_t stagedLibraryCount = 0;
    if (request.CopyHostRuntimeLibraries)
    {
        const std::filesystem::path hostDir = request.HostExecutable.parent_path();
        if (!hostDir.empty() && std::filesystem::is_directory(hostDir, fsError))
        {
            for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(hostDir, fsError))
            {
                if (fsError)
                    break;
                std::error_code entryError;
                if (!entry.is_regular_file(entryError) || entryError)
                    continue;
                if (entry.path() == request.HostExecutable || !IsRuntimeLibraryFile(entry.path()))
                    continue;
                if (!CopyRegularFileChecked(entry.path(), canonicalOutputDir / entry.path().filename(), outError))
                    return false;
                ++stagedLibraryCount;
            }
        }
    }

    const std::filesystem::path entryRelativeFs = PathFromUtf8(manifest.Entry);
    if (!CopyRegularFileChecked(canonicalBundleDir / entryRelativeFs, stagedBundleDir / entryRelativeFs, outError))
        return false;

    for (const std::string& assetPath : manifest.Assets)
    {
        const std::filesystem::path assetRelativeFs = PathFromUtf8(assetPath);
        if (!CopyRegularFileChecked(canonicalBundleDir / assetRelativeFs, stagedBundleDir / assetRelativeFs, outError))
            return false;
    }

    const std::string manifestJson = SerializeStandaloneHostManifest(manifest);
    std::ofstream manifestStream(manifestPath, std::ios::binary | std::ios::trunc);
    if (!manifestStream)
    {
        outError = "Failed to write bundle manifest '" + PathToUtf8(manifestPath) + "'.";
        return false;
    }
    manifestStream.write(manifestJson.data(), static_cast<std::streamsize>(manifestJson.size()));
    manifestStream.flush();
    if (!manifestStream.good())
    {
        outError = "Failed while writing bundle manifest '" + PathToUtf8(manifestPath) + "'.";
        return false;
    }

    outResult.StagedHostPath = stagedHostPath;
    outResult.StagedBundleDir = stagedBundleDir;
    outResult.ManifestPath = manifestPath;
    outResult.StagedAssetCount = manifest.Assets.size();
    outResult.StagedLibraryCount = stagedLibraryCount;
    return true;
}

} // namespace GameEngine::ThreeJsRuntime
