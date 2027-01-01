// SDL owns the entry point on Android and iOS: SDL_main.h renames main for its host.
#if defined(GE_PLATFORM_MOBILE)
#include <SDL3/SDL_main.h>
#endif

#include "PlayerApplication.h"
#include "PlayerCrashHandlers.h"
#include "Benchmark/PlayerBenchmark.h"
#include "PlayerHdrOptions.h"
#include "PlayerLog.h"
#include "PlayerFileOpenList.h"
#if !defined(GE_PLATFORM_MOBILE) && !defined(__EMSCRIPTEN__)
#include "PlayerPlaytest.h"
#endif
#include "PlayerRunOptions.h"
#include "AssetCore/PathNormalization.h"
#include "Core/EngineLoggerBridge.h"
#include "Core/Application.h"
#include "Core/ApplicationPaths.h"
#include "Core/Engine.h"
#include "Core/StandardPaths.h"
#include "Engine/Build/GameConfig.h"
#include "Engine/Build/PackagedGameLayout.h"
#include "Logger/FileSink.h"
#include "Logger/Logger.h"
#if defined(GE_ENABLE_MIMALLOC) && GE_ENABLE_MIMALLOC
#include "Memory/MimallocBootstrap.h"
#endif
#include "Platform/DiscreteGpuPreference.h"
#include "Platform/Thread.h"
#include "Scripting/NativeAotScriptsLibrary.h"
#include "Scripting/ScriptsConfig.h"
#include "Scripting/ScriptingABI.h"
#include "Scripting/ECSABI.h"
#include "Types/PathUtils.h"
#include "ECS/ECS.h"
#include "ECS/Component/ComponentRegistry.h"
#if GE_PLAYER_MOVIE_RECORDER
#include "Rendering/Passes/TemporalDither.h"
#include "Video/VideoWriter.h"
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <optional>
#include <string>
#ifdef _WIN32
#  include <windows.h>
#endif

namespace {

// A refused benchmark plan or an incomplete benchmark or screenshot capture.
constexpr int kCaptureFailedExitCode = 3;

// The directory the build stages game.config and Assets/ in: the executable's directory, or
// Contents/Resources inside a macOS app bundle.
std::filesystem::path StagedContentRoot()
{
    return GameEngine::ApplicationPaths::InstallContentRootFor(GameEngine::ApplicationPaths::GetExecutableDirectory());
}

void ApplyWindowModeOverrides(int argc, char** argv, GameEngine::GameConfig& cfg)
{
    bool cliOverride = false;

    for (int i = 1; i < argc; ++i)
    {
        const std::string arg(argv[i]);
        if (arg == "--fullscreen")
        {
            cfg.windowMode = GameEngine::WindowMode::BorderlessFullscreen;
            cliOverride = true;
        }
        else if (arg == "--exclusive-fullscreen")
        {
            cfg.windowMode = GameEngine::WindowMode::ExclusiveFullscreen;
            cliOverride = true;
        }
        else if (arg == "--windowed")
        {
            cfg.windowMode = GameEngine::WindowMode::Windowed;
            cliOverride = true;
        }
        else if (arg == "--window-mode")
        {
            if (i + 1 >= argc)
            {
                Logger::Log::Error("Player: --window-mode requires windowed, borderless, or exclusive");
                continue;
            }
            GameEngine::WindowMode parsed = GameEngine::WindowMode::Windowed;
            if (!GameEngine::TryParseWindowMode(argv[++i], parsed))
            {
                Logger::Log::Error("Player: Unknown --window-mode value '{}'", argv[i]);
                continue;
            }
            cfg.windowMode = parsed;
            cliOverride = true;
        }
    }

    if (cliOverride)
        return;

    const char* envMode = std::getenv("GE_WINDOW_MODE");
    if (!envMode || envMode[0] == '\0')
        return;

    GameEngine::WindowMode parsed = GameEngine::WindowMode::Windowed;
    if (GameEngine::TryParseWindowMode(envMode, parsed))
        cfg.windowMode = parsed;
    else
        Logger::Log::Warning("Player: Unknown GE_WINDOW_MODE '{}', using game.config value", envMode);
}

#if GE_PLAYER_MOVIE_RECORDER
std::optional<GameEngine::Video::VideoWriterOptions> ParseMovieOptions(int argc, char** argv, const std::filesystem::path& path)
{
    GameEngine::Video::VideoWriterOptions options{};
    options.recordAudio = true;
    // Software-allowed by default: Media Foundation "hardware" H264 routes to
    // whatever GPU registers an encoder MFT and rejects CPU-staged frames on
    // machines where that MFT wants D3D surfaces, so strict-by-default means a
    // fresh install's first recording fails. --require-hardware-encoder opts
    // back into the strict behavior.
    options.requireHardwareAcceleration = false;
    if (path.empty())
        return std::nullopt;
    options.path = path.string();

    for (int i = 1; i < argc; ++i)
    {
        const std::string arg(argv[i]);
        if (arg == "--movie-fps" || arg == "--fixed-fps")
        {
            double fps = 0.0;
            if (i + 1 < argc && GameEngine::TryParsePlayerFrameRate(argv[++i], fps))
                options.fps = fps;
            else
            {
                Logger::Log::Error("Player: {} requires a positive numeric FPS", arg);
                return std::nullopt;
            }
        }
        else if (arg == "--movie-codec")
        {
            if (i + 1 >= argc || std::string_view(argv[i + 1]).starts_with("--"))
            {
                Logger::Log::Error("Player: --movie-codec requires a codec name");
                return std::nullopt;
            }
            const std::string codecName(argv[++i]);
            const auto codec = GameEngine::Video::ParseVideoCodecName(codecName, GameEngine::Video::VideoCodec::Auto);
            std::string normalizedCodecName = codecName;
            std::transform(normalizedCodecName.begin(), normalizedCodecName.end(), normalizedCodecName.begin(), [](unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
            if (codec == GameEngine::Video::VideoCodec::Auto && normalizedCodecName != "auto")
                Logger::Log::Warning("Player: Unknown movie codec '{}', using auto", codecName);
            options.codec = codec;
        }
        else if (arg == "--movie-bitrate")
        {
            uint64_t bitrateKbps = 0;
            if (i + 1 < argc && GameEngine::TryParsePlayerUint64(argv[++i], bitrateKbps) && bitrateKbps > 0)
                options.bitrateKbps = static_cast<uint32_t>(std::min<uint64_t>(bitrateKbps, 1000000ull));
            else
            {
                Logger::Log::Error("Player: --movie-bitrate requires a positive bitrate in Kbps");
                return std::nullopt;
            }
        }
        else if (arg == "--movie-width")
        {
            uint64_t width = 0;
            if (i + 1 < argc && GameEngine::TryParsePlayerUint64(argv[++i], width) && width > 0)
                options.width = static_cast<uint32_t>(std::min<uint64_t>(width, GameEngine::kMaxPlayerFrameExtent));
            else
            {
                Logger::Log::Error("Player: --movie-width requires a positive pixel width");
                return std::nullopt;
            }
        }
        else if (arg == "--movie-height")
        {
            uint64_t height = 0;
            if (i + 1 < argc && GameEngine::TryParsePlayerUint64(argv[++i], height) && height > 0)
                options.height = static_cast<uint32_t>(std::min<uint64_t>(height, GameEngine::kMaxPlayerFrameExtent));
            else
            {
                Logger::Log::Error("Player: --movie-height requires a positive pixel height");
                return std::nullopt;
            }
        }
        else if (arg == "--movie-audio")
        {
            options.recordAudio = true;
        }
        else if (arg == "--no-movie-audio")
        {
            options.recordAudio = false;
        }
        else if (arg == "--movie-fade-in")
        {
            options.fadeInEnabled = true;
        }
        else if (arg == "--no-movie-fade-in")
        {
            options.fadeInEnabled = false;
        }
        else if (arg == "--movie-fade-out")
        {
            options.fadeOutEnabled = true;
        }
        else if (arg == "--no-movie-fade-out")
        {
            options.fadeOutEnabled = false;
        }
        else if (arg == "--movie-fade-color")
        {
            if (i + 1 >= argc || std::string_view(argv[i + 1]).starts_with("--"))
            {
                Logger::Log::Error("Player: --movie-fade-color requires black or white");
                return std::nullopt;
            }
            std::string color(argv[++i]);
            std::transform(color.begin(), color.end(), color.begin(), [](unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
            if (color != "black" && color != "white")
            {
                Logger::Log::Error("Player: --movie-fade-color requires black or white");
                return std::nullopt;
            }
            options.fadeColor = color == "white" ? GameEngine::Video::FadeColor::White : GameEngine::Video::FadeColor::Black;
        }
        else if (arg == "--movie-fade-duration")
        {
            double seconds = 0.0;
            if (i + 1 < argc && GameEngine::TryParsePlayerDouble(argv[++i], seconds) && seconds > 0.0)
                options.fadeDurationSeconds = std::clamp(seconds, 0.01, 60.0);
            else
            {
                Logger::Log::Error("Player: --movie-fade-duration requires a positive duration in seconds");
                return std::nullopt;
            }
        }
        else if (arg == "--require-hardware-encoder")
        {
            options.requireHardwareAcceleration = true;
        }
        else if (arg == "--movie-temporal-dither")
        {
            // The Player has no editor settings, so the editor's experimental
            // toggle reaches a standalone recording the same way every other
            // recording option does: on the command line it already builds
            // (MovieRecorderController). Process-wide state rather than a
            // VideoWriterOptions field — the phase is consumed by the encode
            // PASS, which never sees these options.
            GameEngine::Rendering::Passes::SetTemporalMovieDitherEnabled(true);
        }
    }

    return options;
}
#endif // GE_PLAYER_MOVIE_RECORDER

} // namespace

static int PlayerMainImpl(int argc, char** argv)
{
    GameEngine::Platform::SetCurrentThreadName("Main Thread");

    // Unify this executable's Logger with Engine.dll's BEFORE anything logs.
    // Logger is a static module: the exe and the engine shared library each
    // carry a copy of its state, and without this redirect the two fork —
    // sinks configured below land in one copy while Engine.dll's internal
    // logs drain into the other, unconfigured one (packaged Release games
    // used to emit NO engine-side logs). Same fix the Editor applies at its
    // own startup.
    Logger::Log::RedirectToSharedState(GameEngine::GetEngineLoggerState());

    GameEngine::InstallPlayerCrashHandlers();

    // Initialize logger. The Player is a WIN32-subsystem app in every config, so
    // a console sink alone writes nowhere a player (or a shipped game's crash
    // report) can see. The log file opens once the configuration names the game;
    // until then its records are held, so a configuration that fails to load
    // still leaves its reason in the file.
    if (Logger::Log::GetSinkCount() == 0)
    {
        Logger::Log::Config logCfg;
        logCfg.GlobalMinLevel = Logger::LogLevel::Info;
#if LOGGER_ENABLE_FILE_LOGGING
        // Read before Initialize: until then the global level is Off and does not
        // clamp the file level. GE_LOG_FILE_LEVEL=debug lowers the global level, so
        // the debug lines (the GE_FRAME_TRACE frame times) can reach the file.
        logCfg.GlobalMinLevel = std::min(logCfg.GlobalMinLevel, Logger::ResolveFileLogLevel().level);
#endif
        Logger::Log::Initialize(logCfg);
    }

#if defined(GE_ENABLE_MIMALLOC) && GE_ENABLE_MIMALLOC
    if (const int mimallocVersion = GameEngine::Memory::GetActiveMimallocVersion(); mimallocVersion > 0)
    {
        Logger::Log::Info(
            "Allocator: mimalloc {}.{}.{} (redirected={})",
            mimallocVersion / 10000,
            (mimallocVersion / 100) % 100,
            mimallocVersion % 100,
            GameEngine::Memory::IsMimallocRedirected() ? "yes" : "no");
    }
#endif
#if LOGGER_ENABLE_FILE_LOGGING
    Logger::DeferredSink& heldLogRecords = GameEngine::StartPlayerLog();
#endif

    std::error_code cwdError;
    const auto launchDirectory = std::filesystem::current_path(cwdError);
    const auto runOptions =
        GameEngine::ParsePlayerRunOptions(argc, argv, cwdError ? std::filesystem::path() : launchDirectory);
    if (cwdError || !runOptions)
    {
        if (cwdError)
            Logger::Log::Error("Player: cannot determine the launch directory: {}", cwdError.message());
#if LOGGER_ENABLE_FILE_LOGGING
        GameEngine::OpenPlayerLogFile(heldLogRecords, GameEngine::StandardPaths::UserLogsRoot(GameEngine::GameConfig{}.gameName));
#endif
        return 1;
    }
#if !defined(GE_PLATFORM_MOBILE) && !defined(__EMSCRIPTEN__)
    std::optional<GameEngine::PlayerPlaytest> playtest;
    if (!runOptions->PlaytestPath.empty() && !playtest.emplace().Load(*runOptions))
        return kCaptureFailedExitCode;
#else
    if (!runOptions->PlaytestPath.empty())
    {
        Logger::Log::Error("Player: --playtest requires a desktop Player.");
        return kCaptureFailedExitCode;
    }
#endif
    GameEngine::ApplicationPaths::EnsureWorkingDirectoryMatchesExecutable();
    const auto stagedConfig = StagedContentRoot() / "game.config";
    const auto& configPath = runOptions->ConfigPath.empty() ? stagedConfig : runOptions->ConfigPath;
    GameEngine::GameConfig gameConfig = GameEngine::LoadPlayerGameConfig(stagedConfig, configPath);
#if LOGGER_ENABLE_FILE_LOGGING
    GameEngine::OpenPlayerLogFile(heldLogRecords, GameEngine::StandardPaths::UserLogsRoot(gameConfig.gameName));
#endif
    std::error_code configError;
    if (!runOptions->ConfigPath.empty() && !std::filesystem::is_regular_file(configPath, configError))
    {
        Logger::Log::Error("Player: --config '{}' must name a game configuration file",
                           GameEngine::PathToUtf8(configPath));
        return 1;
    }
    ApplyWindowModeOverrides(argc, argv, gameConfig);

    const GameEngine::PlayerHdrProjectSettings hdrProject{
        gameConfig.hdrEnabled, gameConfig.hdrMode, gameConfig.hdrSwapchainBitDepth};
    const GameEngine::PlayerHdrOptions hdrOptions = GameEngine::ResolvePlayerHdrOptions(
        argc, argv, GameEngine::ReadPlayerHdrEnvironment(), hdrProject);
    GameEngine::LogPlayerHdrOptions(hdrOptions);
    gameConfig.hdrEnabled = hdrOptions.Enabled;
    gameConfig.hdrMode = hdrOptions.Mode;
    gameConfig.hdrSwapchainBitDepth = hdrOptions.BitDepth;
    const bool allowRuntimeHdrToggle = hdrOptions.AllowRuntimeToggle;

    // --file-open-list: the list file is created and the record starts here; the list is written when this function
    // returns, after the application is destroyed. A path under the folder of game.config is listed relative to it.
    const std::optional<GameEngine::PlayerFileOpenList> fileOpenList =
        GameEngine::PlayerFileOpenList::Start(runOptions->FileOpenListPath, configPath.parent_path());
    if (!fileOpenList)
        return 1;
    // The standalone Player is a runtime, not a dev tool: it should never spawn
    // the resident CompileServerHost (a hot-reload/incremental-compile helper that
    // needs the dev .NET SDK). On machines without it, that spawn stalls startup
    // ~60s before timing out. Default it off here; an explicit GE_DISABLE_COMPILE_SERVER
    // in the environment still wins (don't overwrite a pre-set value).
#ifdef _WIN32
    if (!std::getenv("GE_DISABLE_COMPILE_SERVER"))
        _putenv_s("GE_DISABLE_COMPILE_SERVER", "1");
#else
    setenv("GE_DISABLE_COMPILE_SERVER", "1", 0);
#endif

    // Build ApplicationConfig from GameConfig.
    GameEngine::ApplicationConfig appConfig;
    appConfig.Name = gameConfig.gameName;
    appConfig.WindowWidth = gameConfig.windowWidth;
    appConfig.WindowHeight = gameConfig.windowHeight;
    appConfig.Fullscreen = (gameConfig.windowMode != GameEngine::WindowMode::Windowed);
    appConfig.Headless = runOptions->Headless;
    appConfig.HeadlessUnpaced = runOptions->Unpaced;
    appConfig.AudioOutput = runOptions->AudioOutput;
    std::unique_ptr<GameEngine::PlayerBenchmark> benchmark;
    if (!runOptions->BenchmarkPlanPath.empty())
    {
        auto plan = GameEngine::LoadPlayerBenchmarkPlan(runOptions->BenchmarkPlanPath);
        if (!plan)
            return kCaptureFailedExitCode;
        appConfig.Offscreen = plan->Offscreen;
        benchmark = std::make_unique<GameEngine::PlayerBenchmark>(std::move(*plan), runOptions->BenchmarkOutputPath);
    }
    // Resolve the asset root to an absolute path. A relative value from the
    // command line resolves against the LAUNCH cwd (where the user ran the
    // command); without one, the root is the Assets/ the build staged.
    auto assetRoot = runOptions->AssetRoot.empty() ? GameEngine::ApplicationPaths::GetInstallAssetsRoot() : runOptions->AssetRoot;
    assetRoot = GameEngine::AssetPaths::NormalizeMountRoot(assetRoot);
    appConfig.AssetDirectory = assetRoot.string();

    if (!runOptions->AssetRoot.empty())
    {
        const auto projectDb = assetRoot.parent_path() / GameEngine::kDefaultAssetDatabaseFile;
        std::error_code dbEc;
        if (std::filesystem::is_regular_file(projectDb, dbEc))
        {
            appConfig.AssetDatabaseFile = projectDb.string();
            appConfig.AssetDatabaseReadOnly = true;
        }
    }

    // Workspace root holds writable runtime data (shader cache, asset-db cache).
    // Default it to a per-user data directory instead of the executable dir — on
    // macOS the exe lives inside a read-only/codesigned .app bundle, so writing a
    // .Cache next to it pollutes (and invalidates) the bundle. Honors an explicit
    // game-config/CLI override if one is ever added.
    if (appConfig.WorkspaceDirectory.empty())
    {
        appConfig.WorkspaceDirectory =
            GameEngine::StandardPaths::UserDataRoot(gameConfig.gameName).string();
    }

#if GE_PLAYER_MOVIE_RECORDER
    auto movieOptions = ParseMovieOptions(argc, argv, runOptions->MoviePath);
    if (!runOptions->MoviePath.empty() && !movieOptions)
        return 1;
    if (movieOptions)
    {
        constexpr GameEngine::uint32 kMaxMovieWindowWidth = 1920;
        constexpr GameEngine::uint32 kMaxMovieWindowHeight = 1080;
        const GameEngine::uint32 requestedWindowWidth = std::max<GameEngine::uint32>(1, appConfig.WindowWidth);
        const GameEngine::uint32 requestedWindowHeight = std::max<GameEngine::uint32>(1, appConfig.WindowHeight);
        if (requestedWindowWidth > kMaxMovieWindowWidth || requestedWindowHeight > kMaxMovieWindowHeight)
        {
            const double scale = std::min(
                static_cast<double>(kMaxMovieWindowWidth) / static_cast<double>(requestedWindowWidth),
                static_cast<double>(kMaxMovieWindowHeight) / static_cast<double>(requestedWindowHeight));
            appConfig.WindowWidth = std::max<GameEngine::uint32>(
                1,
                static_cast<GameEngine::uint32>(std::lround(static_cast<double>(requestedWindowWidth) * scale)));
            appConfig.WindowHeight = std::max<GameEngine::uint32>(
                1,
                static_cast<GameEngine::uint32>(std::lround(static_cast<double>(requestedWindowHeight) * scale)));
            Logger::Log::Info(
                "Player: Clamped movie capture window from {}x{} to {}x{}; output remains {}x{}",
                requestedWindowWidth,
                requestedWindowHeight,
                appConfig.WindowWidth,
                appConfig.WindowHeight,
                movieOptions->width,
                movieOptions->height);
        }
    }
#else
    if (!runOptions->MoviePath.empty())
    {
        Logger::Log::Error("Player: movie recording needs a build with PLAYER_MOVIE_RECORDER enabled");
        return 1;
    }
#endif

    // Mobile links the NativeAOT scripts when exporting the Player. Desktop
    // looks for the NativeAOT library beside the executable at startup.
#if defined(GE_MOBILE_MANAGED_GAME)
    const bool useNativeAOT = true;
#else
    const auto exeDir = GameEngine::ApplicationPaths::GetExecutableDirectory();
    const bool useNativeAOT = std::filesystem::exists(exeDir / GameEngine::kNativeAotScriptsLibraryName);
#endif

    // Packaged-game detection is a POSITIVE signal from the shipped layout:
    // game.config plus the staged asset-identity manifest (Assets/.assetmanifest),
    // both written into the staged content root by the build pipeline. Established
    // HERE, before any engine/script initialization, so packaged behavior never
    // has to be inferred mid-flight. In packaged mode managed scripts ship
    // PREBUILT (game.config scriptAssemblyPath under Managed/, package
    // assemblies in Managed/Packages/ beside it); the Player only ever LOADS
    // them — csproj generation, dotnet, and the compile server are hard-disabled
    // in ScriptManager. A configured-but-missing assembly is a loud error
    // (incomplete package / stale config), then the CLR stays off rather than
    // falling back to the dev compile pipeline.
    // Only a run that names its asset root looks for the project's editor-built scripts.
    const std::filesystem::path developmentAssetRoot =
        !runOptions->AssetRoot.empty() ? std::filesystem::path(appConfig.AssetDirectory) : std::filesystem::path();
    const GameEngine::PackagedGameLayout packagedLayout = GameEngine::DetectPackagedGameLayout(
        StagedContentRoot(), gameConfig.scriptAssemblyPath, developmentAssetRoot);
    if (packagedLayout.IsPackaged)
    {
        Logger::Log::Info(
            "Player: packaged game layout detected (game.config + Assets/.assetmanifest at '{}') "
            "— packaged script mode, runtime compilation disabled",
            GameEngine::PathToUtf8(packagedLayout.ContentRoot));
    }
    // A Player built without C# scripting loads no assembly, so a missing one is not an error.
#if GE_ENABLE_SCRIPTING
    if (!useNativeAOT && !packagedLayout.PrebuiltScriptAssembly.empty() &&
        !packagedLayout.PrebuiltScriptAssemblyExists)
    {
        Logger::Log::Error(
            "Player: game.config scriptAssemblyPath '{}' not found at '{}' — managed "
            "scripts will not load. A relative path resolves against '{}', also when --config names "
            "another game.config. Correct the path, remove scriptAssemblyPath from game.config "
            "if the game has no C# scripts, or package the game again",
            gameConfig.scriptAssemblyPath, GameEngine::PathToUtf8(packagedLayout.PrebuiltScriptAssembly),
            GameEngine::PathToUtf8(packagedLayout.ContentRoot));
    }
    if (!useNativeAOT && gameConfig.scriptAssemblyPath.empty() && packagedLayout.PrebuiltScriptAssemblyExists)
    {
        Logger::Log::Info(
            "Player: loads the C# scripts in '{}', which the editor built for the project. The Player does "
            "not compile scripts: to change them, open the project in the editor, which builds them again",
            GameEngine::PathToUtf8(packagedLayout.PrebuiltScriptAssembly));
    }
#endif

    GameEngine::ScriptsConfig scriptsConfig =
        GameEngine::BuildPlayerScriptsConfig(packagedLayout, useNativeAOT);
    GameEngine::EngineCore::GetInstance().SetScriptsConfig(scriptsConfig);

#if GE_ENABLE_SCRIPTING
    // Unify the DLL-local logger with this module's state (same fix as the
    // exe<->Engine.dll split): without it, GameEngine.Native.dll logs vanish.
    GE_SetHostLoggerState(GameEngine::GetEngineLoggerState());

    // Share the host's ComponentRegistry with the DLL. (ComponentTypeId is
    // consteval post-Phase-1b — no allocator state to share.)
    GE_SetHostEcsState(
        GameEngine::ECS::ComponentRegistry::GetComponentsPtr(),
        GameEngine::ECS::ComponentRegistry::GetNameToTypeIdPtr(),
        GameEngine::ECS::ComponentRegistry::GetHandlersPtr());
#endif

    if (useNativeAOT)
        Logger::Log::Info("[Player] NativeAOT scripts detected — CoreCLR disabled");

    // Enable .NET diagnostics for debugger attachment in debug builds.
#if defined(_DEBUG) || defined(DEBUG)
    if (!scriptsConfig.disableClr)
    {
#ifdef _WIN32
        _putenv_s("DOTNET_EnableDiagnostics", "1");
#else
        setenv("DOTNET_EnableDiagnostics", "1", 0);
#endif
    }
#endif

    // Create and run the player application. Managed GameSystems tick through
    // ManagedSystemBridge in BOTH script modes (NativeAOT and CoreCLR packaged);
    // the Player has no PlayModeDriver to do it.
    GameEngine::PlayerApplication app(
        appConfig, gameConfig,
        GameEngine::PlayerNeedsManagedSystemBridge(scriptsConfig, useNativeAOT),
#if GE_PLAYER_MOVIE_RECORDER
        movieOptions,
#endif
        runOptions->QuitAfterFrames, allowRuntimeHdrToggle, runOptions->ScreenshotPath,
        runOptions->TextureListPath, runOptions->StartUnfocused);
#if !defined(GE_PLATFORM_MOBILE) && !defined(__EMSCRIPTEN__)
    if (playtest)
        app.SetPlaytest(*playtest);
    if (!runOptions->TerrainPatch.empty())
        app.SetTerrainPatch(runOptions->TerrainPatch);
#endif
    if (benchmark)
        app.SetBenchmark(std::move(benchmark));
    if (runOptions->Headless)
    {
        app.SetFixedFrameRate(runOptions->HeadlessFps);
        Logger::Log::Info("Player: headless, fixed step {} fps{}{}", runOptions->HeadlessFps,
                          runOptions->Unpaced ? ", unpaced" : "",
                          runOptions->QuitAfterFrames > 0
                              ? ", quits after " + std::to_string(runOptions->QuitAfterFrames) + " frames"
                              : std::string());
    }
    try
    {
        if (!app.Initialize())
        {
            Logger::Log::Error("Player: Failed to initialize");
            return GameEngine::Application::kInitializeFailedExitCode;
        }
        const int exitCode = app.Run();
        app.Shutdown();
#if !defined(GE_PLATFORM_MOBILE) && !defined(__EMSCRIPTEN__)
        if (playtest && !playtest->WriteReport(exitCode, app.CaptureSucceeded()) && exitCode == 0)
            return kCaptureFailedExitCode;
#endif
        if (exitCode == 0 && !app.CaptureSucceeded())
            return kCaptureFailedExitCode;
        return exitCode;
    }
    catch (const std::exception& e)
    {
        Logger::Log::Error("Player: Unhandled exception: {}", e.what());
        return -2;
    }
    catch (...)
    {
        Logger::Log::Error("Player: Unhandled non-std exception");
        return -3;
    }
}

// The logger writes from its own thread, and process exit does not wait for it. Every way the
// Player ends returns through here, after the application is destroyed, so the flush keeps the
// last lines of a run.
static int RunPlayer(int argc, char** argv)
{
    const int exitCode = PlayerMainImpl(argc, argv);
    Logger::Log::Flush();
    return exitCode;
}

#ifdef _WIN32
int WINAPI WinMain(_In_ HINSTANCE, _In_opt_ HINSTANCE, _In_ LPSTR, _In_ int)
{
    return RunPlayer(__argc, __argv);
}
#endif

int main(int argc, char** argv)
{
    return RunPlayer(argc, argv);
}
