#include "ThreeJsSession.h"
#include "ThreeJsSceneComponent.h"
#include "ThreeJsSceneSchema.h"

#include "Components/TemplateGroundPlaceholder.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/RenderServices.h"
#include "Logger/Logger.h"

#include <nlohmann/json.hpp>

namespace GameEngine::ThreeJsRuntime
{

namespace
{

std::filesystem::path NormalizeEntryPath(const std::filesystem::path& path)
{
    std::string raw = path.string();
    if (raw.rfind("file://", 0) == 0)
        raw = raw.substr(7);
    const size_t q = raw.find_first_of("?#");
    if (q != std::string::npos)
        raw.resize(q);
    return std::filesystem::path(raw).lexically_normal();
}

} // namespace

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
    m_EmaJsStepMs = 0.0;
    m_EmaGpuRecordMs = 0.0;
    m_EmaFrameMs = 0.0;
    m_HasPrevTickWall = false;

    const std::filesystem::path normalizedEntry = NormalizeEntryPath(config.EntryScript);
    if (normalizedEntry.empty() || !std::filesystem::exists(normalizedEntry))
    {
        outError = "Three.js entry script does not exist: " + normalizedEntry.string();
        m_LastError = outError;
        return false;
    }

    const std::filesystem::path entryDir = normalizedEntry.parent_path();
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
    m_Shims.SetClockPaused(config.StartPaused);

    if (!m_WebGL2Context.Install(m_Runtime, outError))
    {
        m_LastError = outError;
        Stop();
        return false;
    }

    if (!config.ProjectRoot.empty())
        m_WebGpuBridge.SetStreamingRootDirectory(config.ProjectRoot);
    if (!config.ShaderCacheRoot.empty())
        m_WebGpuBridge.SetPipelineCacheDirectory(config.ShaderCacheRoot / "WebGpuPipelineCache");
    if (!m_WebGpuBridge.Install(m_Runtime, outError))
    {
        m_LastError = outError;
        Stop();
        return false;
    }

    RegisterThreeJsSceneComponentAndSchema();
    m_AutoExecuteStandaloneWebGL = config.AutoExecuteStandaloneWebGL;

    m_World = &world;
    m_PageContext.Attach(&world, renderServices, hostViews);
    if (config.EnableSceneMirror)
    {
        m_SceneMirror.Attach(&world, renderServices, config.MirrorRootEntity, config.OnWorldStructureChanged,
                             config.OnRootComponentEdited);
    }
    if (!m_Bridge.Install(m_Runtime, m_Shims, m_PageContext, entryDir, outError))
    {
        m_LastError = outError;
        Stop();
        return false;
    }

    Rendering::IDevice* gpuDevice =
        config.DeviceOverride ? config.DeviceOverride : (renderServices ? renderServices->GetDevice() : nullptr);
    if (gpuDevice != nullptr)
    {
        const bool supportsNativeZeroCopy = gpuDevice->GetAPI() == Rendering::GraphicsAPI::Metal;
        m_WebGpuBridge.SetZeroCopyPreferred(supportsNativeZeroCopy, gpuDevice->GetNativeDeviceHandle());

        const std::filesystem::path shaderCache =
            !config.ShaderCacheRoot.empty()
                ? config.ShaderCacheRoot
                : (!config.ProjectRoot.empty()
                       ? (config.ProjectRoot / "Intermediate" / "ThreeJsShaderCache")
                       : (std::filesystem::temp_directory_path() / "lucia_threejs_shader_cache"));
        if (!m_WebGLRenderer.Initialize(gpuDevice, shaderCache))
        {
            outError = "Failed to initialize NativeWebGLRenderer";
            m_LastError = outError;
            Stop();
            return false;
        }
        m_WebGLRenderer.SetOutputSize(config.Viewport.Width, config.Viewport.Height);
        if (!m_WebGLBridge.Install(m_Runtime, m_WebGLRenderer,
                                   config.EnableSceneMirror ? &m_SceneMirror : nullptr, outError))
        {
            m_LastError = outError;
            Stop();
            return false;
        }
    }

    if (const auto* scene = config.MirrorRootEntity.IsValid()
                                ? world.GetComponent<Components::ThreeJsScene>(config.MirrorRootEntity)
                                : nullptr)
        SyncNativePathTracingFromComponent(*scene);

    if (!m_Runtime.EvaluateModuleFile(normalizedEntry, outError))
    {
        m_LastError = outError;
        Stop();
        return false;
    }

    m_Running = true;
    m_EntryScript = normalizedEntry.string();

    // Run one initial frame so init().then(() => rAF(loop)) + FrameRecorder.flush() populate the ECS scene at once.
    if (!Tick(0.0f, outError))
    {
        Stop();
        return false;
    }

    // Flush queued saved ThreeJsScene overrides and async launch rAF immediately so Edit Mode shows a settled frozen frame.
    for (int pass = 0;
         pass < 3 && ((!m_WebGLRenderer.HasUsedWebGL() && m_SceneMirror.OwnedEntityCount() == 0 &&
                       m_Shims.HasPendingRaf()) ||
                      m_SceneMirror.HasPendingReplayOverrides());
         ++pass)
    {
        if (m_SceneMirror.HasPendingReplayOverrides() && !m_Shims.HasPendingRaf() &&
            !m_Runtime.EvaluateScript("globalThis.__luciaReplayPrimaryScene?.()", "<threejs-restore-edits>", outError))
        {
            Stop();
            return false;
        }
        if (!Tick(0.0f, outError))
        {
            Stop();
            return false;
        }
    }

    if (m_PageContext.OwnedEntityCount() > 0 || m_SceneMirror.OwnedEntityCount() > 0)
    {
        std::vector<ECS::EntityHandle> templateGrounds;
        world.Query<ECS::Read<Components::TemplateGroundPlaceholder>>().Each(
            [&](ECS::EntityHandle entity, const Components::TemplateGroundPlaceholder&) {
                if (ECS::Entity(&world, entity).IsEnabled())
                    templateGrounds.push_back(entity);
            });
        for (const ECS::EntityHandle ground : templateGrounds)
        {
            ECS::Entity(&world, ground).SetEnabled(false);
            m_DisabledTemplateGrounds.push_back(ground);
        }
    }

    Logger::Log::Info("[ThreeJsRuntime] Started session for '{}' ({} entities, {} meshes, {} materials).",
                      m_EntryScript, m_PageContext.OwnedEntityCount() + m_SceneMirror.OwnedEntityCount(),
                      m_PageContext.MeshCount(), m_PageContext.MaterialCount());
    return true;
}

bool ThreeJsSession::Tick(float /*deltaSeconds*/, std::string& outError)
{
    if (!m_Running)
        return true;

    const auto frameStart = std::chrono::steady_clock::now();
    if (m_HasPrevTickWall)
    {
        const double frameMs = std::chrono::duration<double, std::milli>(frameStart - m_PrevTickWall).count();
        m_EmaFrameMs = (m_EmaFrameMs <= 0.0) ? frameMs : (m_EmaFrameMs * 0.85 + frameMs * 0.15);
    }
    m_PrevTickWall = frameStart;
    m_HasPrevTickWall = true;

    const auto jsStart = std::chrono::steady_clock::now();
    if (m_SceneMirror.RefreshRenderer() &&
        !m_Runtime.EvaluateScript("globalThis.__luciaReplayPrimaryScene?.()", "<threejs-renderer-reset>", outError))
    {
        m_LastError = outError;
        return false;
    }
    if (!m_Shims.StepFrame(m_Runtime, outError))
    {
        m_LastError = outError;
        Logger::Log::Error("[ThreeJsRuntime] Frame tick error: {}", outError);
        return false;
    }
    const double jsMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - jsStart).count();
    m_EmaJsStepMs = (m_EmaJsStepMs <= 0.0) ? jsMs : (m_EmaJsStepMs * 0.85 + jsMs * 0.15);

    std::vector<uint8_t> externalRgba;
    uint32_t externalW = 0, externalH = 0;
    WebGpuNativeTextureInfo zeroCopyTex{};
    if (m_WebGL2Context.ConsumeDirtyFrame(externalRgba, externalW, externalH))
    {
        m_WebGLRenderer.PresentExternalRgba8(std::move(externalRgba), externalW, externalH, true);
    }
    else if (m_WebGpuBridge.TryConsumeDirtyFrameZeroCopy(zeroCopyTex))
    {
        Rendering::IDevice::ExternalNativeTextureDesc extDesc{};
        extDesc.NativeDevice = zeroCopyTex.NativeDevice;
        extDesc.NativeTexture = zeroCopyTex.NativeTexture;
        extDesc.Width = zeroCopyTex.Width;
        extDesc.Height = zeroCopyTex.Height;
        extDesc.Format = zeroCopyTex.IsBgra ? Rendering::TextureFormat::BGRA8_UNORM
                                          : Rendering::TextureFormat::RGBA8_UNORM;
        extDesc.Usage = Rendering::TextureUsage::ShaderResource | Rendering::TextureUsage::TransferSrc;
        extDesc.DebugName = "ThreeJs.WebGpuCanvasZeroCopy";
        if (!m_WebGLRenderer.PresentExternalNativeTexture(extDesc, zeroCopyTex.NativeQueue, zeroCopyTex.Generation))
        {
            m_WebGpuBridge.SetZeroCopyPreferred(false);
            if (m_WebGpuBridge.ConsumeDirtyFrame(externalRgba, externalW, externalH, m_AutoExecuteStandaloneWebGL))
                m_WebGLRenderer.PresentExternalRgba8(std::move(externalRgba), externalW, externalH, false);
        }
    }
    else if (m_WebGpuBridge.ConsumeDirtyFrame(externalRgba, externalW, externalH, m_AutoExecuteStandaloneWebGL))
    {
        m_WebGLRenderer.PresentExternalRgba8(std::move(externalRgba), externalW, externalH, false);
    }

    if (const auto wgpuErrors = m_WebGpuBridge.DrainUncapturedErrors(); !wgpuErrors.empty())
    {
        m_LastError = wgpuErrors.back();
        for (const auto& wgpuErr : wgpuErrors)
        {
            std::string dispatchErr;
            const std::string callJs = "if (typeof globalThis.__luciaDispatchWebGpuError === 'function') "
                                       "globalThis.__luciaDispatchWebGpuError(" +
                                       nlohmann::json(wgpuErr).dump() + ");";
            m_Runtime.EvaluateScript(callJs, "<wgpu-uncapturederror>", dispatchErr);
        }
    }

    if (m_AutoExecuteStandaloneWebGL && !m_SceneMirror.UsesNativePresentation() &&
        m_WebGLRenderer.IsInitialized() &&
        (m_WebGLRenderer.HasRecordedPasses() || m_WebGLRenderer.HasPendingExternalPresent() ||
         m_WebGLRenderer.HasPendingPathTraceFrame()))
    {
        const auto gpuStart = std::chrono::steady_clock::now();
        if (!m_WebGLRenderer.ExecuteStandalone(outError))
        {
            m_LastError = outError;
            Logger::Log::Error("[ThreeJsRuntime] Native WebGL execute error: {}", outError);
            return false;
        }
        RecordGpuTimingSample(
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - gpuStart).count());
    }
    ++m_FrameCount;
    if (m_FrameCount == 10 || m_FrameCount == 30 || (m_FrameCount % 120u) == 0u)
    {
        const double fps = (m_EmaFrameMs > 0.001) ? (1000.0 / m_EmaFrameMs) : 0.0;
        Logger::Log::Info(
            "[ThreeJsPerf] frame={} fps={:.1f} frameMs={:.1f} jsStepMs={:.1f} gpuRecordMs={:.1f} res={}x{}",
            m_FrameCount, fps, m_EmaFrameMs, m_EmaJsStepMs, m_EmaGpuRecordMs, m_WebGLRenderer.OutputWidth(),
            m_WebGLRenderer.OutputHeight());
    }
    return true;
}

void ThreeJsSession::SyncNativePathTracingFromComponent(const Components::ThreeJsScene& comp)
{
    const bool wasSharedScene = m_SceneMirror.IsSharedSceneActive();
    const bool usedNativePresentation = m_SceneMirror.UsesNativePresentation();
    const bool externalActive = m_WebGL2Context.IsActive() || m_WebGpuBridge.IsActive();
    const bool useUnified = comp.PathTracingEnabled && (comp.UseNativePathTracer || comp.UseSharedScene || externalActive);

    NativePathTracingSyncConfig ptCfg{};
    ptCfg.PathTracingEnabled = useUnified;
    ptCfg.MaxBounces = static_cast<int32_t>(std::clamp(comp.PathTracingMaxBounces, 1u, 12u));
    ptCfg.SamplesPerPixel = static_cast<int32_t>(std::clamp(comp.PathTracingSamplesPerPixel, 1u, 16u));
    ptCfg.Accumulate = comp.PathTracingAccumulate;
    ptCfg.Denoise = comp.PathTracingDenoise;
    ptCfg.DenoiseStrength = std::clamp(comp.PathTracingDenoiseStrength, 0.0f, 2.0f);
    ptCfg.DenoiseIterations = static_cast<int32_t>(std::clamp(comp.PathTracingDenoiseIterations, 1u, 5u));
    ptCfg.SkyIntensity = std::max(0.05f, comp.PathTracingSkyIntensity);
    m_SceneMirror.SetPresentation(comp.UseSharedScene, ptCfg);

    WebGLPathTracingSettings glPt{};
    glPt.Enabled = comp.PathTracingEnabled && !useUnified;
    glPt.MaxBounces = std::clamp(comp.PathTracingMaxBounces, 1u, 12u);
    glPt.SamplesPerPixel = std::clamp(comp.PathTracingSamplesPerPixel, 1u, 16u);
    glPt.Accumulate = comp.PathTracingAccumulate;
    glPt.Exposure = std::max(0.05f, comp.PathTracingExposure);
    glPt.SkyIntensity = std::max(0.05f, comp.PathTracingSkyIntensity);
    glPt.Denoise = comp.PathTracingDenoise;
    glPt.DenoiseStrength = std::clamp(comp.PathTracingDenoiseStrength, 0.0f, 2.0f);
    glPt.DenoiseIterations = std::clamp(comp.PathTracingDenoiseIterations, 1u, 5u);
    m_WebGLRenderer.SetPathTracingSettings(glPt);

    if (m_Running && (wasSharedScene != comp.UseSharedScene ||
                      usedNativePresentation != m_SceneMirror.UsesNativePresentation()))
    {
        std::string error;
        if (!m_Runtime.EvaluateScript("globalThis.__luciaReplayPrimaryScene?.()", "<threejs-presentation>", error))
            Logger::Log::Warning("[ThreeJsRuntime] Could not redraw after switching presentation: {}", error);
    }
}

void ThreeJsSession::RecordGpuTimingSample(double gpuMs)
{
    m_EmaGpuRecordMs = (m_EmaGpuRecordMs <= 0.0) ? gpuMs : (m_EmaGpuRecordMs * 0.85 + gpuMs * 0.15);
}

void ThreeJsSession::Stop()
{
    const bool wasRunning = m_Running;
    m_Running = false;
    m_Shims.Shutdown();
    m_WebGpuBridge.Shutdown();
    m_WebGL2Context.Shutdown();
    m_WebGLBridge.Shutdown();
    m_Bridge.Shutdown();
    m_Runtime.Shutdown();
    m_WebGLRenderer.Shutdown();
    m_SceneMirror.Shutdown();
    m_PageContext.Shutdown();
    if (m_World)
    {
        for (const ECS::EntityHandle ground : m_DisabledTemplateGrounds)
        {
            if (ground.IsValid() && m_World->IsValid(ground) &&
                m_World->HasComponent<Components::TemplateGroundPlaceholder>(ground))
            {
                ECS::Entity(m_World, ground).SetEnabled(true);
            }
        }
    }
    m_DisabledTemplateGrounds.clear();
    m_World = nullptr;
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
    status.EntityCount = m_PageContext.OwnedEntityCount() + m_SceneMirror.OwnedEntityCount();
    status.MeshCount = m_PageContext.MeshCount();
    status.MaterialCount = m_PageContext.MaterialCount();
    status.TextureCount = m_PageContext.TextureCount();
    status.WebGLActive = m_WebGLRenderer.IsInitialized() && m_WebGLRenderer.HasUsedWebGL();
    status.WebGL2Active = m_WebGL2Context.IsActive();
    status.WebGpuActive = m_WebGpuBridge.IsActive();
    status.WebGpuShaderModules = m_WebGpuBridge.CompiledShaderModuleCount();
    status.WebGpuZeroCopyActive = m_WebGpuBridge.IsZeroCopyActive();
    status.WebGpuZeroCopyFrames = m_WebGpuBridge.ZeroCopyFrameCount();
    status.WebGpuCpuReadbackFrames = m_WebGpuBridge.CpuReadbackFrameCount();
    status.NativePathTracingActive = m_SceneMirror.IsNativePathTracingActive();
    status.SharedSceneActive = m_SceneMirror.IsSharedSceneActive();
    status.PathTracingSupported = m_WebGLRenderer.IsPathTracingSupported() || status.NativePathTracingActive;
    status.PathTracingEnabled = m_WebGLRenderer.PathTracingSettings().Enabled || status.NativePathTracingActive;
    status.PathTracingDenoise = m_WebGLRenderer.PathTracingSettings().Denoise;
    status.PathTracingSamples = m_WebGLRenderer.PathTracingAccumulatedSamples();
    status.ClockPaused = m_Shims.IsClockPaused();
    status.OutputWidth = m_WebGLRenderer.OutputWidth();
    status.OutputHeight = m_WebGLRenderer.OutputHeight();
    status.AudioRunning = m_Shims.AudioEngine().IsRunning();
    status.AudioRms = m_Shims.AudioEngine().LastOutputRms();
    status.AudioActiveNodes = m_Shims.AudioEngine().ActiveNodeCount();
    status.LastJsStepMs = m_EmaJsStepMs;
    status.LastGpuRecordMs = m_EmaGpuRecordMs;
    status.LastFrameMs = m_EmaFrameMs;
    status.SmoothedFps = (m_EmaFrameMs > 0.001) ? (1000.0 / m_EmaFrameMs) : 0.0;
    status.LastError = m_LastError;
    return status;
}

} // namespace GameEngine::ThreeJsRuntime
