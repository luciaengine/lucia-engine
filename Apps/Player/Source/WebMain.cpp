// Shared browser startup and frame entry points for the standalone and Mono hosts.

#include "PhysicsECS/Systems/PhysicsWorldBootstrapSystem.h"
#include "PlayerApplication.h"
#include "WebDistLoader.h"
#include "WebScriptCallbacks.h"

#include "Audio/AudioTypes.h"
#include "Core/EngineLoggerBridge.h"
#include "Core/Engine.h"
#include "Engine/Build/GameConfig.h"
#include "Engine/Rendering/Web/CookedProgramFetches.h"
#include "Logger/Logger.h"
#include "Platform/BrowserFetch.h"
#include "Platform/WebEnvironment.h"
#include "Scripting/ScriptsConfig.h"

#include <emscripten/emscripten.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace
{

// The dist unpacks into MEMFS mirroring the desktop Player's next-to-exe
// layout: the wasm "executable directory" is the FS root.
constexpr const char kContentRoot[] = "/";

GameEngine::PlayerApplication* g_App = nullptr;
// The export ships each cooked program in this folder beside WebPlayer.js (Tools/Web/export_web_player.py,
// kProgramFolder), not in shaders.gepak.
GameEngine::Engine::Renderer::CookedProgramFetches g_CookedPrograms{"shader-programs"};
int g_Frame = 0;
double g_LastHeartbeatMs = 0.0;
constexpr int kHeartbeatFrames = 300;

} // namespace

extern "C" EMSCRIPTEN_KEEPALIVE int GeTickWebPlayer()
{
    ++g_Frame;
    if (g_Frame % kHeartbeatFrames == 0)
    {
        const double nowMs = emscripten_get_now();
        const double fps =
            g_LastHeartbeatMs > 0.0 ? kHeartbeatFrames * 1000.0 / (nowMs - g_LastHeartbeatMs) : 0.0;
        g_LastHeartbeatMs = nowMs;
        std::printf("WEBPLAYER: heartbeat frame=%d fps=%.1f\n", g_Frame, fps);
    }
    g_CookedPrograms.Advance();
    if (!g_App->PollEventsAndTick())
    {
        // Exit was requested (device loss, script quit). The page stays up;
        // stop ticking and leave the final log state visible on the console.
        Logger::Log::Info("WebPlayer: main loop ended (exit code {})", 0);
        return 0;
    }
    return 1;
}

extern "C" EMSCRIPTEN_KEEPALIVE int GeStartWebPlayer()
{
    // Diagnostic switches first: the query string is this host's environment,
    // and engine subsystems read theirs as they initialize.
    GameEngine::Platform::Web::ImportEnvironmentFromUrl();

    Logger::Log::RedirectToSharedState(GameEngine::GetEngineLoggerState());
    if (Logger::Log::GetSinkCount() == 0)
    {
        Logger::Log::Config logCfg;
        logCfg.GlobalMinLevel = Logger::LogLevel::Info;
        Logger::Log::Initialize(logCfg);
    }

    std::printf("WEBPLAYER: boot (threads=%d)\n",
#if defined(GE_WASM_SINGLE_THREAD)
                0
#else
                1
#endif
    );

    const std::filesystem::path contentRoot{kContentRoot};
    GameEngine::WebPlayer::WebDistInfo dist;
    std::string distError;
    if (!GameEngine::WebPlayer::LoadWebDist(contentRoot, dist, distError))
    {
        Logger::Log::Error("WebPlayer: no loadable export dist — {}", distError);
        return 1;
    }
    std::printf("WEBPLAYER: dist '%s' loaded (entry scene '%s')\n", dist.ProjectName.c_str(),
                dist.EntryScene.c_str());

    GameEngine::GameConfig gameConfig = GameEngine::LoadGameConfig(contentRoot / "game.config");
    GameEngine::PhysicsECS::PhysicsWorldBootstrapSystem::SetProjectSettings(gameConfig.physics);

    GameEngine::ApplicationConfig appConfig;
    appConfig.Name = gameConfig.gameName;
    appConfig.WindowWidth = gameConfig.windowWidth;
    appConfig.WindowHeight = gameConfig.windowHeight;
    appConfig.Fullscreen = false; // the canvas is the window; CSS sizes it
    appConfig.AudioOutput = GameEngine::Audio::AudioOutput::Device;
    appConfig.AssetDirectory = (contentRoot / "Assets").string();
    // MEMFS is writable; keep runtime caches inside the content mount.
    appConfig.WorkspaceDirectory = (contentRoot / ".workspace").string();

    // The browser host owns the Mono runtime.
    GameEngine::ScriptsConfig scriptsConfig;
    scriptsConfig.disableClr = true;
    GameEngine::EngineCore::GetInstance().SetScriptsConfig(scriptsConfig);

    // Mount streamed external stores before Engine::Initialize initializes AssetManager
    // unless the page URL already provided an explicit GE_HTTP_RANGE_BASE_URL override.
    if (!dist.HttpRangeStreamFolder.empty())
    {
        const std::string streamUrl = GameEngine::Platform::Web::LocateBesideModule(dist.HttpRangeStreamFolder);
        if (!streamUrl.empty())
        {
            setenv("GE_HTTP_RANGE_BASE_URL", streamUrl.c_str(), /*overwrite=*/0);
            Logger::Log::Info("WebPlayer: configured HTTP Range stream root '{}' -> '{}'",
                              appConfig.AssetDirectory, streamUrl);
        }
    }

    // Materials compile while the application starts, so the fetcher is in place first.
    g_CookedPrograms.Install();
    static GameEngine::PlayerApplication app(appConfig, gameConfig,
                                             GameEngine::WebPlayer::Scripts.Initialize != nullptr);
    g_App = &app;
    if (!app.Initialize())
    {
        Logger::Log::Error("WebPlayer: Failed to initialize");
        return 1;
    }
    std::printf("WEBPLAYER: initialized (%ux%u, scene '%s')\n", appConfig.WindowWidth,
                appConfig.WindowHeight, gameConfig.startupScene.c_str());

    return 0;
}
