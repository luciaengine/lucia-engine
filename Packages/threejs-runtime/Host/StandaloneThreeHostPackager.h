#pragma once

#include "StandaloneHostManifest.h"
#include "StandaloneHostOptions.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace GameEngine::ThreeJsRuntime
{

/// Inputs for staging a self-contained standalone native Three.js bundle directory.
struct StandaloneThreeHostPackageRequest
{
    std::filesystem::path BundleDir;
    std::filesystem::path OutputDir;
    std::filesystem::path HostExecutable;
    std::string EntryRelativePath = "game.js";
    std::string Title = std::string(StandaloneHostOptions::kDefaultTitle);
    HostRendererMode DefaultRenderer = HostRendererMode::WebGpu;
    uint32_t Width = StandaloneHostOptions::kDefaultWidth;
    uint32_t Height = StandaloneHostOptions::kDefaultHeight;
    /// Explicit bundle-relative asset paths; when empty, all regular files under BundleDir are discovered.
    std::vector<std::string> AssetRelativePaths;
    bool CopyHostRuntimeLibraries = true;
    StandaloneHostPathTracingConfig PathTracing{};
};

/// Paths and counts produced by `StageStandaloneThreeHostPackage`.
struct StandaloneThreeHostPackageResult
{
    std::filesystem::path StagedHostPath;
    std::filesystem::path StagedBundleDir;
    std::filesystem::path ManifestPath;
    size_t StagedAssetCount = 0;
    size_t StagedLibraryCount = 0;
};

/// Stages the native host executable, optional runtime libraries, JS entry bundle, assets, and manifest.json.
bool StageStandaloneThreeHostPackage(const StandaloneThreeHostPackageRequest& request,
                                     StandaloneThreeHostPackageResult& outResult,
                                     std::string& outError);

} // namespace GameEngine::ThreeJsRuntime
