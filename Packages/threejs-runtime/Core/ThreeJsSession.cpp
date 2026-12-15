#include "ThreeJsSession.h"

#include "Logger/Logger.h"

namespace GameEngine::ThreeJsRuntime
{

ThreeJsSession::~ThreeJsSession()
{
    Stop();
}

bool ThreeJsSession::Start(const ThreeJsSessionConfig& config, ECS::World& world,
                           Engine::Renderer::RenderServices* renderServices, HostViews* hostViews,
                           std::string& outError)
{
    Stop();
    m_LastError.clear();
    m_FrameCount = 0;

    if (config.EntryScript.empty() || !std::filesystem::exists(config.EntryScript))
    {
        outError = "Three.js entry script does not exist: " + config.EntryScript.string();
        m_LastError = outError;
        return false;
    }

    const std::filesystem::path entryDir = config.EntryScript.parent_path();
    const std::filesystem::path baseDir = config.ProjectRoot.empty() ? entryDir : config.ProjectRoot;

    ModuleLoaderConfig loaderConfig;
    loaderConfig.ThreeRoot = config.ThreeRoot;
    loaderConfig.WebLibraryRoot = config.WebLibraryRoot;
    loaderConfig.ProjectRoot = baseDir;

    if (!m_Runtime.Initialize(loaderConfig, outError))
    {
        m_LastError = outError;
        Stop();
        return false;
    }

    if (!m_Shims.Install(m_Runtime, config.Viewport, entryDir, outError))
    {
        m_LastError = outError;
        Stop();
        return false;
    }

    m_PageContext.Attach(&world, renderServices, hostViews);
    if (!m_Bridge.Install(m_Runtime, m_Shims, m_PageContext, entryDir, outError))
    {
        m_LastError = outError;
        Stop();
        return false;
    }

    if (!m_Runtime.EvaluateModuleFile(config.EntryScript, outError))
    {
        m_LastError = outError;
        Stop();
        return false;
    }

    m_Running = true;
    m_EntryScript = config.EntryScript.string();

    // Run one initial frame so init().then(() => rAF(loop)) + FrameRecorder.flush() populate the ECS scene at once.
    if (!Tick(0.0f, outError))
    {
        Stop();
        return false;
    }

    Logger::Log::Info("[ThreeJsRuntime] Started session for '{}' ({} entities, {} meshes, {} materials).",
                      m_EntryScript, m_PageContext.OwnedEntityCount(), m_PageContext.MeshCount(),
                      m_PageContext.MaterialCount());
    return true;
}

bool ThreeJsSession::Tick(float /*deltaSeconds*/, std::string& outError)
{
    if (!m_Running)
        return true;

    if (!m_Shims.StepFrame(m_Runtime, outError))
    {
        m_LastError = outError;
        Logger::Log::Error("[ThreeJsRuntime] Frame tick error: {}", outError);
        return false;
    }
    ++m_FrameCount;
    return true;
}

void ThreeJsSession::Stop()
{
    const bool wasRunning = m_Running;
    m_Running = false;
    m_Shims.Shutdown();
    m_Bridge.Shutdown();
    m_Runtime.Shutdown();
    m_PageContext.Shutdown();
    if (wasRunning)
        Logger::Log::Info("[ThreeJsRuntime] Stopped session '{}'.", m_EntryScript);
    m_EntryScript.clear();
    m_FrameCount = 0;
}

ThreeJsSessionStatus ThreeJsSession::GetStatus() const
{
    ThreeJsSessionStatus status;
    status.Running = m_Running;
    status.EntryScript = m_EntryScript;
    status.FrameCount = m_FrameCount;
    status.AbiTickCount = m_Bridge.TickCount();
    status.EntityCount = m_PageContext.OwnedEntityCount();
    status.MeshCount = m_PageContext.MeshCount();
    status.MaterialCount = m_PageContext.MaterialCount();
    status.TextureCount = m_PageContext.TextureCount();
    status.LastError = m_LastError;
    return status;
}

} // namespace GameEngine::ThreeJsRuntime
