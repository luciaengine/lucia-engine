#include "Engine/Build/WebExportRunner.h"
#include "Core/ApplicationPaths.h"
#include "Core/Engine.h"
#include "WebExportContent.h"
#include "AssetCore/GUID.h"

#include "Core/Application.h"
#include "Types/PathUtils.h"
#include "Engine/Build/BuildPipeline.h"
#include "Engine/Build/CancellableShellProcess.h"
#include "Engine/Build/GameConfig.h"
#include "Engine/Build/MaterialVariantCookTool.h"
#include "Engine/GameUI/UIScaleProjectSettings.h"
#include "Platform/Process.h"

#include <cstdlib>
#include <vector>

namespace GameEngine {
namespace {

/// A usable wasm Player template holds the three files the emscripten link produces
/// (it expands the shell into WebPlayer.html) and the notices the WebPlayer build writes.
constexpr const char* kPlayerLinkFiles[] = {"WebPlayer.html", "WebPlayer.js", "WebPlayer.wasm"};
constexpr const char* kPlayerNoticesFile = "THIRD_PARTY_NOTICES.md";

/// wasm build trees the engine's own presets produce, newest-first by
/// preference: a Release template ships smaller, a Debug one is what a
/// developer usually has.
constexpr const char* kWasmPresetBinDirs[] = {"build/wasm-release/bin", "build/wasm-debug/bin"};

/// Locate Tools/Web/export_web_player.py: the project root first (a project
/// living inside an engine tree), then upwards from the Editor executable.
/// Both walks leave the staged output on purpose: the script reads engine and
/// package shader sources from the repository it sits in, so Web export is a
/// development feature that runs only against an engine source tree.
std::filesystem::path FindExportScript(const std::filesystem::path& projectRoot)
{
    const std::filesystem::path relative = std::filesystem::path("Tools") / "Web" / "export_web_player.py";

    if (!projectRoot.empty())
    {
        const auto inProject = ApplicationPaths::FindFileUpward(projectRoot, relative);
        if (!inProject.empty())
            return inProject;
    }
    return ApplicationPaths::FindFileUpward(ApplicationPaths::GetExecutableDirectory(), relative);
}

bool HoldsPlayerLinkFiles(const std::filesystem::path& directory)
{
    if (directory.empty())
        return false;
    std::error_code ec;
    for (const char* file : kPlayerLinkFiles)
    {
        if (!std::filesystem::is_regular_file(directory / file, ec))
            return false;
    }
    return true;
}

bool IsPlayerTemplateDir(const std::filesystem::path& directory)
{
    std::error_code ec;
    return HoldsPlayerLinkFiles(directory) && std::filesystem::is_regular_file(directory / kPlayerNoticesFile, ec);
}

/// The first tried directory that holds the link files but not the notices: a template
/// that the WebPlayer build wrote before it wrote the notices. Empty when there is none.
std::filesystem::path FindTemplateWithoutNotices(const std::vector<std::filesystem::path>& tried)
{
    for (const auto& directory : tried)
    {
        if (HoldsPlayerLinkFiles(directory))
            return directory;
    }
    return {};
}

/// Resolve the wasm Player template, recording every location tried so a
/// failure can say where it looked.
std::filesystem::path FindPlayerTemplate(const std::filesystem::path& projectRoot,
                                         const std::filesystem::path& engineRoot,
                                         const std::filesystem::path& configured,
                                         std::vector<std::filesystem::path>& outTried)
{
    if (!configured.empty())
    {
        std::filesystem::path path = configured;
        if (path.is_relative() && !projectRoot.empty())
            path = projectRoot / path;
        outTried.push_back(path);
        return IsPlayerTemplateDir(path) ? path : std::filesystem::path{};
    }

    if (!engineRoot.empty())
    {
        for (const char* binDir : kWasmPresetBinDirs)
        {
            const auto candidate = engineRoot / binDir;
            outTried.push_back(candidate);
            if (IsPlayerTemplateDir(candidate))
                return candidate;
        }
    }
    return {};
}

std::string DescribePaths(const std::vector<std::filesystem::path>& paths)
{
    std::string joined;
    for (const auto& path : paths)
    {
        if (!joined.empty())
            joined += ", ";
        joined += PathToUtf8(path);
    }
    return joined.empty() ? std::string("nowhere — no engine tree found") : joined;
}

} // namespace

bool RunWebExport(const BuildSettings& settings,
                  BuildPipeline& pipeline,
                  const WebExportInputs& inputs,
                  const std::function<void(const std::string& line)>& onLine,
                  std::string& outError)
{
    if (settings.projectRoot.empty())
    {
        outError = "Web export needs an open project. Open a project, then build again.";
        return false;
    }
    if (settings.outputDirectory.empty() || settings.outputDirectory == settings.projectRoot)
    {
        outError = "Web export output directory resolves to the project root, and the export "
                   "replaces that directory. Set a build folder in Settings > Build > Web.";
        return false;
    }
    if (!HasExactUtf8Form(settings.outputDirectory))
    {
        outError = "Web export cannot write to the output folder '" + PathToUtf8(settings.outputDirectory) +
                   "': a folder name in its path holds a character that cannot be passed to another "
                   "program. Rename that folder, then build again.";
        return false;
    }

    const auto exportScript = FindExportScript(settings.projectRoot);
    if (exportScript.empty())
    {
        outError = "Web export script not found (Tools/Web/export_web_player.py). Web export is a "
                   "development feature: it runs from an engine source tree and a packaged Editor "
                   "does not ship it. Run an Editor built from the engine repo, or place the "
                   "project inside that repo.";
        return false;
    }
    // <engine root>/Tools/Web/export_web_player.py
    const auto engineRoot = exportScript.parent_path().parent_path().parent_path();

    std::vector<std::filesystem::path> templatesTried;
    const auto playerTemplate = FindPlayerTemplate(settings.projectRoot, engineRoot, inputs.playerTemplate, templatesTried);
    if (playerTemplate.empty())
    {
        const auto withoutNotices = FindTemplateWithoutNotices(templatesTried);
        if (!withoutNotices.empty())
        {
            outError = PathToUtf8(withoutNotices) + " has no " + kPlayerNoticesFile +
                       ". Build the WebPlayer target again in the wasm build tree that holds it, for "
                       "example: cmake --build --preset wasm-debug --target WebPlayer.";
            return false;
        }
        outError = "No wasm Player template found (looked in: " + DescribePaths(templatesTried) +
                   "). Build one with: Tools/emsdk/setup.sh && cmake --preset wasm-debug && "
                   "cmake --build --preset wasm-debug --target WebPlayer — then point "
                   "Settings > Build > Web > Player template at the directory holding "
                   "WebPlayer.html, WebPlayer.js, WebPlayer.wasm and THIRD_PARTY_NOTICES.md (the "
                   "WebPlayer build writes all four).";
        return false;
    }

    const PythonExecutableSearch python = FindPythonExecutable();
    if (python.Executable.empty())
    {
        outError = "Web export needs Python 3. " + python.Error + " Then restart the Editor.";
        return false;
    }

    const auto materialCook = FindMaterialVariantCook();
    if (materialCook.empty())
    {
        outError = "MaterialVariantCook was not found next to this Editor. Build it with: "
                   "cmake --build <build dir> --target MaterialVariantCook.";
        return false;
    }

    const auto shaderPackages = inputs.shaderPackagesRoot;
    std::error_code ec;
    if (!std::filesystem::is_directory(shaderPackages, ec))
    {
        outError = "This Editor has no staged shader packages at " + PathToUtf8(shaderPackages) +
                   ", which the Web export cooks to WGSL. Rebuild the Editor so its assets are staged.";
        return false;
    }

    // The project directory holds no game.config; the export needs one, and the
    // Editor's build settings are what a desktop package would be built from.
    const auto tempRoot = std::filesystem::temp_directory_path(ec);
    const auto scratch = tempRoot / ("lucia-web-" + GUID::Generate().ToString());
    if (ec || !std::filesystem::create_directory(scratch, ec))
    {
        outError = "Cannot create a temporary directory for the Web export: " + scratch.generic_string();
        return false;
    }
    struct ScratchCleanup
    {
        std::filesystem::path Path;
        ~ScratchCleanup()
        {
            std::error_code error;
            std::filesystem::remove_all(Path, error);
        }
    } cleanup{scratch};
    auto& engine = EngineCore::GetInstance();
    std::vector<std::string> warnings;
    DesktopMaterialCookInputs materialCookInputs;
    if (!StageWebExportContent(engine.GetAssetManager(), settings, engine.GetResolvedAssetRoot(),
                               scratch, materialCookInputs, warnings, outError))
        return false;
    if (onLine)
    {
        for (const auto& warning : warnings)
            onLine(warning);
    }
    const auto generatedConfig = scratch / "game.config";
    GameConfig config = settings.playerConfig;
    config.physics = LoadProjectPhysicsSettings(settings.projectRoot);
    config.uiScale = UIScaleProjectSettings::Load(settings.projectRoot);
    if (!SaveGameConfig(generatedConfig, config))
    {
        outError = "Failed to write the generated game.config at " + PathToUtf8(generatedConfig) +
                   ". Check that the build folder is writable.";
        return false;
    }

    const auto contentList = scratch / kWebExportContentListName;
    ProcessLaunch launch{.Executable = PathToUtf8(python.Executable),
                         .Arguments = {PathToUtf8(exportScript), "--project", PathToUtf8(settings.projectRoot),
                                       "--game-config", PathToUtf8(generatedConfig), "--content-list",
                                       PathToUtf8(contentList), "--out", PathToUtf8(settings.outputDirectory),
                                       "--template", PathToUtf8(playerTemplate), "--shaderpkg-dir",
                                       PathToUtf8(shaderPackages), "--material-cook", PathToUtf8(materialCook)}};
    if (!materialCookInputs.MeshLayouts.empty())
    {
        launch.Arguments.emplace_back("--mesh-layouts");
        launch.Arguments.push_back(PathToUtf8(materialCookInputs.MeshLayouts));
    }
    if (!materialCookInputs.ImportedMaterials.empty())
    {
        launch.Arguments.emplace_back("--imported-materials");
        launch.Arguments.push_back(PathToUtf8(materialCookInputs.ImportedMaterials));
    }
#if !defined(_WIN32)
    // The cook starts glslc; a Finder-launched Editor inherits a PATH
    // without the usual package-manager prefixes.
    launch.Environment.push_back({"PATH", PathWithPackageManagerFolders()});
#endif

    std::string lastLine;
    const ShellProcessResult result = pipeline.RunProcess(launch, [&lastLine, &onLine](const std::string& line) {
        if (!line.empty())
            lastLine = line;
        if (onLine)
            onLine(line);
    });


    if (result.cancelled || pipeline.IsCancelled())
    {
        outError = "Web export cancelled";
        return false;
    }
    if (result.exitCode != 0)
    {
        outError = "Web export failed";
        if (!lastLine.empty())
            outError += ": " + lastLine;
        return false;
    }
    return true;
}

} // namespace GameEngine
