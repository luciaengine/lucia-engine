#include "ThreeJsEditorPlugin.h"

#include "Core/Engine.h"
#include "Core/ThreeJsSession.h"
#include "Editor/Registries/EditorMenuRegistry.h"
#include "Logger/Logger.h"
#include "UI/EditorIcons.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>

namespace GameEngine::ThreeJsRuntime
{

namespace
{

nlohmann::json StatusJson(const ThreeJsSessionStatus& status)
{
    return nlohmann::json{
        {"running", status.Running},
        {"entry", status.EntryScript},
        {"frameCount", status.FrameCount},
        {"abiTickCount", status.AbiTickCount},
        {"entities", status.EntityCount},
        {"meshes", status.MeshCount},
        {"materials", status.MaterialCount},
        {"textures", status.TextureCount},
        {"lastError", status.LastError},
    };
}

std::string LowerCaseExtension(const std::filesystem::path& path)
{
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return ext;
}

std::filesystem::path ResolvePathParam(const nlohmann::json& params, const char* key,
                                       const std::filesystem::path& projectRoot)
{
    if (const auto it = params.find(key); it != params.end() && it->is_string())
    {
        const std::filesystem::path p(it->get<std::string>());
        if (p.is_relative() && !projectRoot.empty())
            return (projectRoot / p).lexically_normal();
        return p.lexically_normal();
    }
    return {};
}

std::filesystem::path FirstExistingDir(std::initializer_list<std::filesystem::path> candidates)
{
    std::error_code ec;
    std::filesystem::path firstNonEmpty;
    for (const auto& candidate : candidates)
    {
        if (candidate.empty())
            continue;
        if (firstNonEmpty.empty())
            firstNonEmpty = candidate;
        if (std::filesystem::is_directory(candidate, ec))
            return candidate.lexically_normal();
    }
    return firstNonEmpty.lexically_normal();
}

void ResolveModuleRoots(const std::filesystem::path& entryScript, const std::filesystem::path& projectRoot,
                        const std::filesystem::path& explicitThree, const std::filesystem::path& explicitWeb,
                        std::filesystem::path& outThreeRoot, std::filesystem::path& outWebLibraryRoot)
{
    const std::filesystem::path entryDir = entryScript.parent_path();
    std::filesystem::path sourceThree;
    std::filesystem::path sourceWeb;
#ifdef GE_THREEJS_SOURCE_ROOT
    const std::filesystem::path repoRoot(GE_THREEJS_SOURCE_ROOT);
    sourceThree = repoRoot / "Apps" / "WebLibrary" / "ts" / "node_modules" / "three";
    sourceWeb = repoRoot / "Apps" / "WebLibrary" / "ts" / "dist" / "src";
#endif

    outThreeRoot = FirstExistingDir({
        explicitThree,
        projectRoot.empty() ? std::filesystem::path{} : (projectRoot / "node_modules" / "three"),
        entryDir.empty() ? std::filesystem::path{} : (entryDir / "node_modules" / "three"),
        sourceThree,
    });
    outWebLibraryRoot = FirstExistingDir({
        explicitWeb,
        projectRoot.empty() ? std::filesystem::path{} : (projectRoot / "node_modules" / "@openengine" / "web" / "dist" / "src"),
        entryDir.empty() ? std::filesystem::path{} : (entryDir / "node_modules" / "@openengine" / "web" / "dist" / "src"),
        sourceWeb,
    });
}

} // namespace

ThreeJsEditorPlugin::ThreeJsEditorPlugin()
    : m_Session(std::make_unique<ThreeJsSession>())
    , m_Alive(std::make_shared<bool>(true))
{
}

ThreeJsEditorPlugin::~ThreeJsEditorPlugin()
{
    if (m_Alive)
        *m_Alive = false;
}

const Plugins::PluginDescriptor& ThreeJsEditorPlugin::GetDescriptor() const
{
    static const Plugins::PluginDescriptor descriptor{"threejs-runtime.editor", "Three.js Native Runtime", "0.1.0",
                                                      true};
    return descriptor;
}

void ThreeJsEditorPlugin::OnEditorAttach(const Editor::EditorHostServices&)
{
    m_Attached = true;
    std::weak_ptr<bool> alive = m_Alive;

    auto& menuRegistry = Editor::EditorMenuRegistry::Get();
    m_RunDemoMenuItem = menuRegistry.RegisterMenuItem({"Tools/Three.js/Run Demo", 0, [this, alive] {
        const auto lock = alive.lock();
        if (!lock || !*lock || !m_Attached)
            return;
        std::filesystem::path demoPath;
#ifdef GE_THREEJS_SOURCE_ROOT
        demoPath = std::filesystem::path(GE_THREEJS_SOURCE_ROOT) / "Apps" / "WebLibrary" / "examples" / "three" / "main.js";
#endif
        std::error_code ec;
        if (demoPath.empty() || !std::filesystem::is_regular_file(demoPath, ec))
        {
            Logger::Log::Warning("[ThreeJsEditorPlugin] Built-in demo script not found at '{}'.", demoPath.string());
            return;
        }
        std::string err;
        if (!StartSession(demoPath, {}, {}, 1280, 720, 1.0, err))
            Logger::Log::Error("[ThreeJsEditorPlugin] Failed to run Three.js demo: {}", err);
    }});

    m_StopMenuItem = menuRegistry.RegisterMenuItem({"Tools/Three.js/Stop Session", 10, [this, alive] {
        const auto lock = alive.lock();
        if (!lock || !*lock || !m_Attached || !m_Session)
            return;
        m_Session->Stop();
    }});

    menuRegistry.RegisterAssetFileMenuItem(
        {"Run Three.js Script",
         0,
         EditorIcons::kPlay,
         [alive](const std::filesystem::path& file) {
             const auto lock = alive.lock();
             if (!lock || !*lock)
                 return false;
             const std::string ext = LowerCaseExtension(file);
             return ext == ".js" || ext == ".mjs";
         },
         [this, alive](const std::filesystem::path& file) {
             const auto lock = alive.lock();
             if (!lock || !*lock || !m_Attached)
                 return;
             std::string err;
             if (!StartSession(file, {}, {}, 1280, 720, 1.0, err))
                 Logger::Log::Error("[ThreeJsEditorPlugin] Failed to run '{}': {}", file.string(), err);
         }});
}

bool ThreeJsEditorPlugin::StartSession(const std::filesystem::path& entryScript,
                                       const std::filesystem::path& explicitThree,
                                       const std::filesystem::path& explicitWeb, int32_t width, int32_t height,
                                       double devicePixelRatio, std::string& outError)
{
    ECS::World* world = EngineCore::GetInstance().GetPrimaryWorld();
    Engine::Renderer::RenderServices* rs = EngineCore::GetInstance().GetRenderServices();
    if (!world || !rs)
    {
        outError = "Primary ECS World or RenderServices is not available";
        return false;
    }

    const std::filesystem::path projectRoot = EngineCore::GetInstance().GetWorkspaceRoot();
    ThreeJsSessionConfig config;
    config.EntryScript = entryScript.is_relative() && !projectRoot.empty()
                             ? (projectRoot / entryScript).lexically_normal()
                             : entryScript.lexically_normal();
    ResolveModuleRoots(config.EntryScript, projectRoot, explicitThree, explicitWeb, config.ThreeRoot,
                       config.WebLibraryRoot);
    config.ProjectRoot = projectRoot;
    config.Viewport.Width = width;
    config.Viewport.Height = height;
    config.Viewport.DevicePixelRatio = devicePixelRatio;

    if (!m_Session->Start(config, *world, rs, nullptr, outError))
    {
        if (outError.empty())
            outError = "Failed to start Three.js session";
        return false;
    }

    m_LastUpdate = std::chrono::steady_clock::now();
    m_HasLastUpdate = true;
    return true;
}

void ThreeJsEditorPlugin::OnEditorUpdate()
{
    if (!m_Session || !m_Session->IsRunning())
    {
        m_HasLastUpdate = false;
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    float dt = 1.0f / 60.0f;
    if (m_HasLastUpdate)
        dt = std::clamp(std::chrono::duration<float>(now - m_LastUpdate).count(), 0.0f, 0.25f);
    m_LastUpdate = now;
    m_HasLastUpdate = true;

    std::string err;
    if (!m_Session->Tick(dt, err))
    {
        Logger::Log::Error("[ThreeJsEditorPlugin] Stopping session after error: {}", err);
        m_Session->Stop();
    }
}

void ThreeJsEditorPlugin::OnSceneInvalidated()
{
    if (m_Session && m_Session->IsRunning())
        m_Session->Stop();
}

void ThreeJsEditorPlugin::OnEditorShutdown()
{
    m_Attached = false;
    if (m_Alive)
        *m_Alive = false;
    m_RunDemoMenuItem.Reset();
    m_StopMenuItem.Reset();
    if (m_Session)
        m_Session->Stop();
}

bool ThreeJsEditorPlugin::TryInvokeCommand(std::string_view method, const nlohmann::json& params,
                                           nlohmann::json& outResult)
{
    if (method == "threejs_status")
    {
        outResult = StatusJson(m_Session->GetStatus());
        return true;
    }

    if (method == "threejs_stop")
    {
        m_Session->Stop();
        outResult = StatusJson(m_Session->GetStatus());
        outResult["stopped"] = true;
        return true;
    }

    if (method == "threejs_run")
    {
        if (!params.contains("entry") || !params["entry"].is_string())
        {
            outResult = nlohmann::json{{"error", "threejs_run requires string parameter 'entry'"}};
            return true;
        }

        const std::filesystem::path projectRoot = EngineCore::GetInstance().GetWorkspaceRoot();
        const std::filesystem::path entry(params["entry"].get<std::string>());
        const std::filesystem::path explicitThree = ResolvePathParam(params, "threeRoot", projectRoot);
        const std::filesystem::path explicitWeb = ResolvePathParam(params, "webLibraryRoot", projectRoot);

        std::string err;
        if (!StartSession(entry, explicitThree, explicitWeb, params.value("width", 1280), params.value("height", 720),
                          params.value("devicePixelRatio", 1.0), err))
        {
            outResult = nlohmann::json{{"error", err}};
            return true;
        }

        outResult = StatusJson(m_Session->GetStatus());
        return true;
    }

    return false;
}

} // namespace GameEngine::ThreeJsRuntime
