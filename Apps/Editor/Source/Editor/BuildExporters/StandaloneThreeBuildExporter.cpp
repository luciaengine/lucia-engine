#include "Editor/BuildExporters/StandaloneThreeBuildExporter.h"

#include "AssetCore/GUID.h"
#include "Editor/EditorPaths.h"
#include "Editor/Registries/BuildExporterRegistry.h"
#include "Editor/Settings/BuildSettingsStore.h"
#include "Editor/Settings/SettingsStore.h"
#include "Engine/Build/BuildPipeline.h"
#include "Engine/Build/BuildPlatforms.h"
#include "Engine/Build/OutputPromotion.h"
#include "Logger/Logger.h"
#include "Platform/Process.h"
#include "Types/PathUtils.h"
#if defined(GE_HAS_THREEJS_STANDALONE_HOST)
#include "Host/StandaloneThreeHostPackager.h"
#endif

#include <filesystem>
#include <fstream>
#include <sstream>
#include <utility>
#include <nlohmann/json.hpp>

namespace GameEngine::Editor
{
namespace
{

bool RunStandaloneThreeBuild(const BuildSettings& settings, BuildPipeline& pipeline,
                             const BuildExporterDescriptor::ProgressCallback& progress)
{
    const auto fail = [&pipeline, &progress](std::string message) {
        const bool cancelled = pipeline.IsCancelled();
        progress(BuildProgress{BuildProgress::Stage::Failed, 0.0f, message, {message}, {}, cancelled});
        return false;
    };
    if (pipeline.IsCancelled())
        return fail("Standalone Three.js export cancelled.");
    if (settings.scenes.size() != 1)
        return fail("Standalone Three.js needs exactly one scene. Choose it in this platform's build settings.");

    const auto toolRoot = GetEditorGlobalPaths().installToolsRoot / "StandaloneThree";
    const auto script = toolRoot / "export.mjs";
#if defined(_WIN32)
    const auto sceneTool = settings.runtimeDepsPath / "SceneSubsetCook.exe";
#else
    const auto sceneTool = settings.runtimeDepsPath / "SceneSubsetCook";
#endif
    std::error_code error;
    if (!std::filesystem::is_regular_file(script, error) ||
        !std::filesystem::is_regular_file(sceneTool, error) ||
        !std::filesystem::is_regular_file(toolRoot / "node_modules" / "esbuild" / "package.json", error))
    {
        return fail("Standalone Three.js tools are missing from this Editor installation. "
                    "For a source build, run npm ci in Apps/WebLibrary/ts and rebuild the Editor.");
    }

    const auto output = settings.outputDirectory;
    std::filesystem::create_directories(output.parent_path(), error);
    if (error)
        return fail("Could not create the Standalone Three.js build folder: " + error.message());

    // Stage alongside the destination so a failed export leaves the last build intact.
    auto staging = output;
    staging += ".staging-" + GUID::Generate().ToString();
    struct StagingCleanup
    {
        const std::filesystem::path& Path;
        ~StagingCleanup()
        {
            std::error_code ignored;
            std::filesystem::remove_all(Path, ignored);
        }
    } cleanup{staging};

    auto hostMetaPath = staging;
    hostMetaPath += ".host-meta.json";
    struct HostMetaCleanup
    {
        const std::filesystem::path& Path;
        ~HostMetaCleanup()
        {
            std::error_code ignored;
            std::filesystem::remove(Path, ignored);
        }
    } hostMetaCleanup{hostMetaPath};

    progress(BuildProgress{BuildProgress::Stage::PreparingProject, 0.05f, "Exporting Standalone Three.js..."});
    const auto scene = std::filesystem::path("Assets") / PathFromUtf8(settings.scenes.front());
    ProcessLaunch launch{
        .Executable = "node",
        .Arguments = {PathToUtf8(script), "--project", PathToUtf8(settings.projectRoot),
                      "--scene", PathToUtf8(scene), "--scene-tool", PathToUtf8(sceneTool),
                      "--output", PathToUtf8(staging), "--host-meta", PathToUtf8(hostMetaPath)},
        .StderrJoinsStdout = true,
    };
#if !defined(_WIN32)
    launch.Environment.push_back({"PATH", PathWithPackageManagerFolders()});
#endif
    auto projectSettings = OpenProjectSettings(settings.projectRoot);
    std::string settingsError;
    if (!projectSettings.Load(&settingsError))
        return fail(settingsError);
    bool serverSimulation = false;
    if (projectSettings.TryGetBool(BuildPlatformPrefKey(settings.platformName, "serverSimulation"), serverSimulation) &&
        serverSimulation)
    {
        launch.Arguments.push_back("--server-simulation");
    }

    std::string lastLine;
    const auto result = pipeline.RunProcess(launch, [&lastLine](const std::string& line) {
        if (!line.empty())
        {
            lastLine = line;
            Logger::Log::Info("Standalone Three.js: {}", line);
        }
    });
    if (result.cancelled || pipeline.IsCancelled())
        return fail("Standalone Three.js export cancelled.");
    if (result.exitCode == -1)
        return fail("Could not start Node.js. Install Node.js 20 or later and restart the Editor.");
    if (result.exitCode != 0)
        return fail(lastLine.empty() ? "Standalone Three.js export failed." : lastLine);

#if defined(GE_HAS_THREEJS_STANDALONE_HOST)
    std::filesystem::path nativeStaging;
    bool nativeHost = false;
    if (projectSettings.TryGetBool(BuildPlatformPrefKey(settings.platformName, "nativeHost"), nativeHost) &&
        nativeHost)
    {
#if defined(_WIN32)
        constexpr std::string_view kHostExecutableName = "ThreeJsStandaloneHost.exe";
#else
        constexpr std::string_view kHostExecutableName = "ThreeJsStandaloneHost";
#endif
        error.clear();
        std::filesystem::path hostExecutable = settings.runtimeDepsPath / PathFromUtf8(kHostExecutableName);
        if (!std::filesystem::is_regular_file(hostExecutable, error))
        {
            error.clear();
            hostExecutable = settings.runtimeDepsPath.parent_path() / "Apps" / "ThreeJsStandaloneHost" /
                             PathFromUtf8(kHostExecutableName);
        }
        if (!std::filesystem::is_regular_file(hostExecutable, error))
        {
            return fail("Standalone Three.js native host executable is missing from this Editor installation. "
                        "Build the ThreeJsStandaloneHost target and retry.");
        }

        ThreeJsRuntime::StandaloneThreeHostPackageRequest packageRequest{};
        packageRequest.BundleDir = staging;
        nativeStaging = staging;
        nativeStaging += "-native";
        packageRequest.OutputDir = nativeStaging;
        packageRequest.HostExecutable = hostExecutable;
        packageRequest.EntryRelativePath = "game.js";
        packageRequest.Title = PathToUtf8(settings.projectRoot.filename());
        if (packageRequest.Title.empty())
            packageRequest.Title = "Lucia Three.js App";

        ThreeJsRuntime::StandaloneHostPathTracingConfig ptConfig{};
        if (std::ifstream metaFile(hostMetaPath, std::ios::binary); metaFile.is_open())
        {
            std::ostringstream buf;
            buf << metaFile.rdbuf();
            const nlohmann::json metaJson = nlohmann::json::parse(buf.str(), nullptr, false);
            if (!metaJson.is_discarded() && metaJson.is_object())
            {
                const float exposureVal = metaJson.value("exposure", 1.0f);
                if (metaJson.contains("pathTracing") && metaJson["pathTracing"].is_object())
                {
                    const nlohmann::json& pt = metaJson["pathTracing"];
                    ptConfig.HasConfig = true;
                    ptConfig.Enabled = pt.value("enabled", false);
                    ptConfig.MaxBounces = pt.value("maxBounces", 4u);
                    ptConfig.SamplesPerPixel = pt.value("samplesPerPixel", 1u);
                    ptConfig.Accumulate = pt.value("accumulate", true);
                    ptConfig.Denoise = pt.value("denoise", true);
                    ptConfig.DenoiseStrength = pt.value("denoiseStrength", 1.0f);
                    ptConfig.DenoiseIterations = pt.value("denoiseIterations", 3u);
                    ptConfig.SkyIntensity = pt.value("skyIntensity", 1.0f);
                    ptConfig.RadianceClamp = pt.value("radianceClamp", 32.0f);
                    ptConfig.Exposure = pt.value("exposure", exposureVal);
                }
            }
        }
        packageRequest.PathTracing = ptConfig;

        std::string rendererPref;
        if (projectSettings.TryGetString(BuildPlatformPrefKey(settings.platformName, "nativeRenderer"), rendererPref) &&
            !rendererPref.empty() && rendererPref != "auto")
        {
            ThreeJsRuntime::HostRendererMode parsedMode = ThreeJsRuntime::HostRendererMode::WebGpu;
            if (!ThreeJsRuntime::ParseHostRendererMode(rendererPref, parsedMode))
                return fail("Invalid Standalone Three.js nativeRenderer setting '" + rendererPref +
                            "'. Expected 'auto', 'webgpu', or 'pathtrace'.");
            packageRequest.DefaultRenderer = parsedMode;
        }
        else
        {
            packageRequest.DefaultRenderer = ptConfig.Enabled ? ThreeJsRuntime::HostRendererMode::PathTrace
                                                              : ThreeJsRuntime::HostRendererMode::WebGpu;
        }

        ThreeJsRuntime::StandaloneThreeHostPackageResult packageResult{};
        std::string packageError;
        if (!ThreeJsRuntime::StageStandaloneThreeHostPackage(packageRequest, packageResult, packageError))
            return fail(packageError);
    }
    struct NativeStagingCleanup
    {
        const std::filesystem::path& Path;
        ~NativeStagingCleanup()
        {
            if (Path.empty())
                return;
            std::error_code ignored;
            std::filesystem::remove_all(Path, ignored);
        }
    } nativeCleanup{nativeStaging};
#endif

    BuildProgress finished{BuildProgress::Stage::Complete, 1.0f,
                           "Standalone Three.js export complete: " + PathToUtf8(output)};
    if (!PromoteBuildOutput(staging, output, finished.errors, finished.warnings,
                            [&pipeline]() { return pipeline.IsCancelled(); }))
    {
        finished.currentStage = BuildProgress::Stage::Failed;
        finished.cancelled = pipeline.IsCancelled();
        finished.statusMessage = finished.errors.empty() ? "Could not publish the Standalone Three.js build."
                                                          : finished.errors.front();
        progress(finished);
        return false;
    }
#if defined(GE_HAS_THREEJS_STANDALONE_HOST)
    if (!nativeStaging.empty() &&
        !PromoteBuildOutput(nativeStaging, output / "NativeHost", finished.errors, finished.warnings,
                            [&pipeline]() { return pipeline.IsCancelled(); }))
    {
        finished.currentStage = BuildProgress::Stage::Failed;
        finished.cancelled = pipeline.IsCancelled();
        finished.statusMessage = finished.errors.empty() ? "Could not publish the Standalone Three.js native host."
                                                          : finished.errors.front();
        progress(finished);
        return false;
    }
#endif
    progress(finished);
    return true;
}

} // namespace

void RegisterStandaloneThreeBuildExporter()
{
    BuildExporterDescriptor exporter;
    exporter.ExporterId = "standaloneThreeJs";
    exporter.DisplayName = "Standalone Three.js";
    exporter.HandlesPlatform = [](std::string_view platform) { return platform == kStandaloneThreeBuildPlatformName; };
    exporter.Run = &RunStandaloneThreeBuild;
    BuildExporterRegistry::Get().Register(std::move(exporter));
}

} // namespace GameEngine::Editor
