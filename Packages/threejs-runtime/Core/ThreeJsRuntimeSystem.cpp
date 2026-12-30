#include "Core/ThreeJsRuntimeSystem.h"

#include "Assets/AssetManager.h"
#include "Core/Engine.h"
#include "Core/NativePathTracer.h"
#include "Core/NativeWebGLRenderer.h"
#include "Core/ThreeJsSceneComponent.h"
#include "Core/ThreeJsSceneSchema.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Query.h"
#include "Engine/Build/PackagedGameLayout.h"
#include "Logger/Logger.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace GameEngine::ThreeJsRuntime
{
namespace
{

std::filesystem::path StripFileSchemePath(std::string_view raw)
{
    if (raw.rfind("file://", 0) == 0)
        raw.remove_prefix(7);
    const size_t q = raw.find_first_of("?#");
    if (q != std::string_view::npos)
        raw = raw.substr(0, q);
    return std::filesystem::path(raw);
}

std::filesystem::path ResolveRuntimeScriptPath(std::string_view stored, const std::filesystem::path& contentRoot)
{
    if (stored.empty())
        return {};

    const std::filesystem::path p = StripFileSchemePath(stored);
    if (p.empty())
        return {};

    std::error_code ec;
    if (p.is_absolute())
        return p.lexically_normal();

    auto& engine = EngineCore::GetInstance();
    auto probeRelative = [&](const std::filesystem::path& rel) -> std::filesystem::path {
        if (rel.empty())
            return {};
        if (const std::filesystem::path resolved = engine.GetAssetManager().ResolveAssetPath(rel);
            !resolved.empty() && std::filesystem::exists(resolved, ec))
        {
            return resolved.lexically_normal();
        }
        if (!contentRoot.empty())
        {
            const std::filesystem::path candidate = (contentRoot / rel).lexically_normal();
            if (std::filesystem::exists(candidate, ec))
                return candidate;
        }
        if (const std::filesystem::path assetRoot = engine.GetResolvedAssetRoot(); !assetRoot.empty())
        {
            const std::filesystem::path candidate = (assetRoot / rel).lexically_normal();
            if (std::filesystem::exists(candidate, ec))
                return candidate;
        }
        if (const std::filesystem::path workspaceRoot = engine.GetWorkspaceRoot(); !workspaceRoot.empty())
        {
            const std::filesystem::path candidate = (workspaceRoot / rel).lexically_normal();
            if (std::filesystem::exists(candidate, ec))
                return candidate;
        }
        return {};
    };

    if (const std::filesystem::path found = probeRelative(p); !found.empty())
        return found;

    const std::string genericStr = p.generic_string();
    if (genericStr.size() > 7 &&
        (genericStr[0] == 'A' || genericStr[0] == 'a') && (genericStr[1] == 's' || genericStr[1] == 'S') &&
        (genericStr[2] == 's' || genericStr[2] == 'S') && (genericStr[3] == 'e' || genericStr[3] == 'E') &&
        (genericStr[4] == 't' || genericStr[4] == 'T') && (genericStr[5] == 's' || genericStr[5] == 'S') &&
        genericStr[6] == '/')
    {
        if (const std::filesystem::path found = probeRelative(std::filesystem::path(genericStr.substr(7)));
            !found.empty())
            return found;
    }

    return p.lexically_normal();
}

bool HasDirectory(const std::filesystem::path& candidate, const std::filesystem::path& markerSubpath)
{
    if (candidate.empty())
        return false;
    std::error_code ec;
    if (!std::filesystem::is_directory(candidate, ec))
        return false;
    return markerSubpath.empty() || std::filesystem::exists(candidate / markerSubpath, ec);
}

bool IsDescendantOrEqual(const std::filesystem::path& child, const std::filesystem::path& ancestor)
{
    if (child.empty() || ancestor.empty())
        return false;
    std::error_code ec;
    const std::filesystem::path rel = std::filesystem::relative(child, ancestor, ec);
    return !ec && !rel.empty() && *rel.begin() != "..";
}

// Auto-discovers packaged or project-local module roots without ever reaching outside contentRoot/entryDir.
std::filesystem::path DiscoverRuntimeModuleRoot(const std::filesystem::path& entryPath,
                                                const std::filesystem::path& contentRoot,
                                                const std::vector<std::filesystem::path>& contentRelativeCandidates,
                                                const std::filesystem::path& entryRelativeSuffix,
                                                const std::filesystem::path& markerSubpath)
{
    std::filesystem::path cur = entryPath.parent_path();
    for (int depth = 0; depth < 6 && !cur.empty(); ++depth)
    {
        if (!contentRoot.empty() && !IsDescendantOrEqual(cur, contentRoot) && cur != contentRoot)
            break;
        const std::filesystem::path candidate = (cur / entryRelativeSuffix).lexically_normal();
        if (HasDirectory(candidate, markerSubpath))
            return candidate;
        const std::filesystem::path parent = cur.parent_path();
        if (parent == cur)
            break;
        cur = parent;
    }

    if (!contentRoot.empty())
    {
        for (const std::filesystem::path& rel : contentRelativeCandidates)
        {
            const std::filesystem::path candidate = (contentRoot / rel).lexically_normal();
            if (HasDirectory(candidate, markerSubpath))
                return candidate;
        }
    }
    return {};
}

} // namespace

ThreeJsRuntimeSystem::ThreeJsRuntimeSystem(Engine::Renderer::RenderServices* renderServices)
    : m_RenderServices(renderServices)
    , m_Session(std::make_unique<ThreeJsSession>())
{
    RegisterThreeJsSceneComponentAndSchema();
}

ThreeJsRuntimeSystem::~ThreeJsRuntimeSystem()
{
    StopSession();
}

Engine::Renderer::RenderServices* ThreeJsRuntimeSystem::ResolveRenderServices() const
{
    return m_RenderServices ? m_RenderServices : EngineCore::GetInstance().GetRenderServices();
}

void ThreeJsRuntimeSystem::StopSession()
{
    Engine::Renderer::RenderServices* rs = m_RegisteredRenderServices ? m_RegisteredRenderServices : ResolveRenderServices();
    if (rs)
        rs->ClearExternalRuntimePresentCallback(this);
    m_RegisteredRenderServices = nullptr;

    m_InputForwarder.ReleaseAll(m_Session.get(), EngineCore::GetInstance().GetInputSystem());
    if (m_Session)
        m_Session->Stop();
    m_CurrentEntity = {};
    m_CurrentEntryKey.clear();
}

void ThreeJsRuntimeSystem::Update(ECS::World& world, float32 deltaTime)
{
    Engine::Renderer::RenderServices* rs = ResolveRenderServices();
    if (!rs || rs->IsRuntimeExternalPresentManagedByEditor())
    {
        if (m_Session && m_Session->IsRunning())
            StopSession();
        return;
    }

    ECS::EntityHandle activeEntity{};
    Components::ThreeJsScene activeComp{};
    world.Query<ECS::Read<Components::ThreeJsScene>>().Each(
        [&](ECS::EntityHandle e, const Components::ThreeJsScene& comp) {
            if (!activeEntity.IsValid() && !GetEntryScript(comp).empty())
            {
                activeEntity = e;
                activeComp = comp;
            }
        });

    if (!activeEntity.IsValid())
    {
        if (m_Session && m_Session->IsRunning())
            StopSession();
        m_FailedKey.clear();
        return;
    }

    const std::filesystem::path contentRoot =
        ProjectRootForAssetRoot(EngineCore::GetInstance().GetResolvedAssetRoot());
    const std::filesystem::path workspaceRoot = EngineCore::GetInstance().GetWorkspaceRoot();
    const std::filesystem::path entryPath =
        ResolveRuntimeScriptPath(GetEntryScript(activeComp), contentRoot);
    std::filesystem::path threeRoot =
        ResolveRuntimeScriptPath(GetThreeRoot(activeComp), contentRoot);
    if (!HasDirectory(threeRoot, {}))
    {
        threeRoot = DiscoverRuntimeModuleRoot(
            entryPath, contentRoot,
            {
                std::filesystem::path("Assets") / "node_modules" / "three",
                std::filesystem::path("node_modules") / "three",
                std::filesystem::path("Packages") / "threejs-runtime" / "Assets" / "three",
                std::filesystem::path("Assets") / "Vendor" / "three",
                std::filesystem::path("Assets") / "three",
            },
            std::filesystem::path("node_modules") / "three",
            std::filesystem::path("build") / "three.module.js");
    }
    std::filesystem::path webRoot =
        ResolveRuntimeScriptPath(GetWebLibraryRoot(activeComp), contentRoot);
    if (!HasDirectory(webRoot, {}))
    {
        webRoot = DiscoverRuntimeModuleRoot(
            entryPath, contentRoot,
            {
                std::filesystem::path("Assets") / "node_modules" / "@lucia" / "web" / "dist" / "src",
                std::filesystem::path("node_modules") / "@lucia" / "web" / "dist" / "src",
                std::filesystem::path("Packages") / "threejs-runtime" / "Assets" / "web",
            },
            std::filesystem::path("node_modules") / "@lucia" / "web" / "dist" / "src",
            "index.js");
    }
    if (!HasDirectory(webRoot, {}))
    {
        // Legacy fallback for projects that still install @openengine/web.
        webRoot = DiscoverRuntimeModuleRoot(
            entryPath, contentRoot,
            {
                std::filesystem::path("Assets") / "node_modules" / "@openengine" / "web" / "dist" / "src",
                std::filesystem::path("node_modules") / "@openengine" / "web" / "dist" / "src",
            },
            std::filesystem::path("node_modules") / "@openengine" / "web" / "dist" / "src",
            "index.js");
    }

    const std::string desiredKey =
        std::to_string(activeEntity.Bits()) + "|" + entryPath.generic_string() + "|" +
        threeRoot.generic_string() + "|" + webRoot.generic_string();

    if (m_Session->IsRunning() && (m_CurrentEntity != activeEntity || m_CurrentEntryKey != desiredKey))
        StopSession();

    const float clampedScale = std::clamp(activeComp.ResolutionScale, 0.25f, 2.0f);
    if (std::abs(clampedScale - m_ResolutionScale) > 1e-4f)
    {
        m_ResolutionScale = clampedScale;
        m_LastTargetW = 0;
        m_LastTargetH = 0;
    }

    if (!m_Session->IsRunning())
    {
        if (desiredKey == m_FailedKey)
            return;

        m_ResolutionScale = clampedScale;
        if (m_LastTargetW == 0 || m_LastTargetH == 0)
        {
            m_LastTargetW = 1280;
            m_LastTargetH = 720;
        }

        ThreeJsSessionConfig config{};
        config.EntryScript = entryPath;
        config.ThreeRoot = threeRoot;
        config.WebLibraryRoot = webRoot;
        config.ProjectRoot = !contentRoot.empty() ? contentRoot : workspaceRoot;
        config.ShaderCacheRoot =
            !workspaceRoot.empty()
                ? (workspaceRoot / ".Cache" / "ThreeJsShaderCache").lexically_normal()
                : (std::filesystem::temp_directory_path() / "lucia_threejs_shader_cache");
        config.Viewport.Width = static_cast<int32_t>(m_LastTargetW);
        config.Viewport.Height = static_cast<int32_t>(m_LastTargetH);
        config.AutoExecuteStandaloneWebGL = false;
        config.StartPaused = false;
        config.EnableSceneMirror = activeComp.UseSharedScene || activeComp.PathTracingEnabled;
        config.MirrorRootEntity = activeEntity;

        m_InputForwarder.ReleaseAll(nullptr, EngineCore::GetInstance().GetInputSystem());

        std::string err;
        if (!m_Session->Start(config, world, rs, nullptr, err))
        {
            Logger::Log::Error("[ThreeJsRuntimeSystem] Failed to start '{}': {}", entryPath.string(), err);
            m_FailedKey = desiredKey;
            return;
        }

        m_CurrentEntity = activeEntity;
        m_CurrentEntryKey = desiredKey;
        m_FailedKey.clear();
        m_RegisteredRenderServices = rs;
        rs->SetExternalRuntimePresentCallback(
            this, [this](Rendering::RenderGraph::RGFrame& frame, uint32_t width, uint32_t height) {
                return HandleExternalPresent(frame, width, height);
            });
    }

    m_Session->SyncNativePathTracingFromComponent(activeComp);
    m_InputForwarder.ForwardInput(*m_Session, EngineCore::GetInstance().GetInputSystem());

    std::string tickErr;
    const float dt = std::clamp(static_cast<float>(deltaTime), 0.0f, 0.25f);
    if (!m_Session->Tick(dt, tickErr))
    {
        Logger::Log::Error("[ThreeJsRuntimeSystem] Stopping session after error: {}", tickErr);
        StopSession();
    }
}

bool ThreeJsRuntimeSystem::HasScheduledWork(ECS::World& world)
{
    if ((m_Session && m_Session->IsRunning()) || m_CurrentEntity.IsValid() || m_RegisteredRenderServices != nullptr)
        return true;
    return world.Query<ECS::Read<Components::ThreeJsScene>>().Count() != 0u;
}

Engine::Renderer::RenderServices::ExternalRuntimePresentResult
ThreeJsRuntimeSystem::HandleExternalPresent(Rendering::RenderGraph::RGFrame& frame, uint32_t width, uint32_t height)
{
    Engine::Renderer::RenderServices::ExternalRuntimePresentResult result{};
    if (!m_Session || !m_Session->IsRunning())
        return result;

    uint32_t vpW =
        std::clamp(static_cast<uint32_t>(std::lround(static_cast<double>(width) * m_ResolutionScale)), 64u, 3840u);
    uint32_t vpH =
        std::clamp(static_cast<uint32_t>(std::lround(static_cast<double>(height) * m_ResolutionScale)), 64u, 3840u);
#ifdef PLATFORM_STEAMDECK
    if (m_ResolutionScale <= 1.001f && (vpW > 1920u || vpH > 1080u))
    {
        const double fit = std::min(1920.0 / static_cast<double>(vpW), 1080.0 / static_cast<double>(vpH));
        vpW = std::max(64u, static_cast<uint32_t>(std::lround(static_cast<double>(vpW) * fit)));
        vpH = std::max(64u, static_cast<uint32_t>(std::lround(static_cast<double>(vpH) * fit)));
    }
#endif
    if (vpW != m_LastTargetW || vpH != m_LastTargetH)
    {
        m_LastTargetW = vpW;
        m_LastTargetH = vpH;
        m_Session->Shims().ResizeViewport(static_cast<int32_t>(vpW), static_cast<int32_t>(vpH), 1.0);
        std::string resizeErr;
        m_Session->JsRuntime().EvaluateScript("window.dispatchEvent({ type: 'resize' });", "<threejs-resize>",
                                              resizeErr);
    }

    if (m_Session->SceneMirror().UsesNativePresentation())
        return result;

    NativeWebGLRenderer& gl = m_Session->WebGLRenderer();
    if (!gl.HasUsedWebGL())
        return result;

    const Rendering::TextureHandle outTex = gl.EnsureAndGetOutputTexture();
    if (!outTex.IsValid())
        return result;

    const bool hasPendingWork =
        gl.HasRecordedPasses() || gl.HasPendingExternalPresent() || gl.HasPendingPathTraceFrame();
    if (!hasPendingWork && gl.PrimaryColorState() == Rendering::ResourceState::Undefined)
        return result;
    const Rendering::ResourceState initState =
        hasPendingWork ? gl.PrimaryColorState() : Rendering::ResourceState::ShaderResource;
    const Rendering::RenderGraph::RGTexture rgTex =
        frame.ImportExternalTexture("ThreeJs.RuntimeOutput", outTex, initState, Rendering::TextureFormat::RGBA8_UNORM);
    if (!rgTex.IsValid())
        return result;

    if (hasPendingWork)
    {
        ThreeJsSession* session = m_Session.get();
        frame.AddPass(
            "ThreeJs.RuntimePresent", Rendering::PassPhase::kOverlay,
            [rgTex](Rendering::RenderGraph::RGPassBuilder& p) {
                p.Write(rgTex, Rendering::RenderGraph::RGTextureWrite::CopyDst);
            },
            [session](Rendering::RenderGraph::RGContext& ctx) {
                const auto gpuStart = std::chrono::steady_clock::now();
                session->WebGLRenderer().NotifyPrimaryColorState(Rendering::ResourceState::CopyDest);
                session->WebGLRenderer().RecordFrame(*ctx.Cmd, Rendering::ResourceState::CopyDest);
                session->RecordGpuTimingSample(
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - gpuStart).count());
            });
        gl.NotifyPrimaryColorState(Rendering::ResourceState::ShaderResource);
    }

    result.Color = rgTex;
    result.IsEncodedSrgb = true;
    result.Active = true;
    return result;
}

} // namespace GameEngine::ThreeJsRuntime
