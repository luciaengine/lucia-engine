#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Engine/Hosting/RuntimeHost.h"
#include "SplineRecipes/SplineRecipeSystem.h"

#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "Components/Rendering/Camera.h"
#include "Components/Transform.h"
#include "Core/Application.h"
#include "Core/ApplicationPaths.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECSModules/Rendering/RenderingLoop.h"
#include "ECSModules/Rendering/Systems/RenderGraphBuildSystem.h"
#include "Engine/GameUI/GameUIHost.h"
#include "Engine/GameUI/GameplayUI.h"
#include "Engine/Hosting/HostViews.h"
#include "Engine/Hosting/HudPointer.h"
#include "Engine/Hosting/RuntimeFrameReadback.h"
#include "Engine/Loading/SceneLoader.h"
#include "Engine/Rendering/Camera.h"
#include "Engine/Rendering/FrameOrchestrator.h"
#include "Engine/Rendering/Pipeline/PipelineFrameResources.h"
#include "Engine/Rendering/RenderDeviceContext.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ViewFinalize.h"
#include "Engine/Rendering/ViewReadbackUtils.h"
#include "Engine/Rendering/VkValidationRequest.h"
#include "Engine/Settings/PlayerSettings.h"
#include "Engine/Settings/PlayerSettingsHost.h"
#include "Input/InputSystem.h"
#include "Logger/Logger.h"
#include "Platform/Window.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/DeviceFormatting.h"
#include "Rendering/Core/ReverseZ.h"
#include "Rendering/Passes/SRGBEncodePass.h"
#include "Rendering/Passes/TemporalDither.h"
#include "UI/UIManager.h"
#include "UI/UITextureSpace.h"

#if !defined(GE_PLATFORM_MOBILE)
#include <GLFW/glfw3.h>
#endif
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <span>
#include <utility>

namespace GameEngine {

namespace
{
// Applies a fullscreen window mode; the windowed mode is the window as created.
void ApplyFullscreenMode(Platform::Window& window, WindowMode mode)
{
    switch (mode)
    {
    case WindowMode::Windowed:
        break;

    case WindowMode::BorderlessFullscreen:
    {
        // Borderless fullscreen: windowed mode, no decorations, sized to monitor resolution.
        // This avoids exclusive fullscreen mode change (faster alt-tab, no resolution switch).
        if (window.IsFullscreen())
            window.SetFullscreen(false);
        window.SetDecorated(false);
#if !defined(GE_PLATFORM_MOBILE)
        GLFWmonitor* monitor = glfwGetPrimaryMonitor();
        const GLFWvidmode* videoMode = monitor ? glfwGetVideoMode(monitor) : nullptr;
        if (videoMode)
        {
            window.SetPosition(0, 0);
            window.SetWindowSize(videoMode->width, videoMode->height);
        }
#endif
        break;
    }

    case WindowMode::ExclusiveFullscreen:
        if (!window.IsFullscreen())
            window.SetFullscreen(true);
        break;
    }
}
} // namespace

using Rendering::TextureFormat;

RuntimeHost::RuntimeHost(Application& application, RuntimeHostDesc desc, RuntimeHostHooks hooks)
    : m_Application(application)
    , m_Desc(std::move(desc))
    , m_Hooks(std::move(hooks))
    , m_RenderGraphDiagnostics(std::getenv("GE_RG_DIAG") && std::getenv("GE_RG_DIAG")[0] == '1')
{
}

RuntimeHost::~RuntimeHost() = default;

bool RuntimeHost::InitWindow()
{
    if (m_Application.GetConfig().Headless)
    {
        Logger::Log::Info("Runtime: headless, no window");
        return true;
    }

    if (m_Application.GetConfig().Offscreen)
        return true;

    // GLFW init lifecycle (including the macOS COCOA_CHDIR_RESOURCES /
    // COCOA_MENUBAR hints) is handled inside Platform::Window. See
    // Engine/Modules/Platform/Source/Window.cpp.
    m_Window = std::make_unique<Platform::Window>();
    Platform::WindowDesc desc{};
    desc.Title = m_Desc.Title;
    desc.Width = static_cast<int>(m_Desc.WindowWidth);
    desc.Height = static_cast<int>(m_Desc.WindowHeight);
    desc.FocusOnShow = m_Desc.FocusOnShow;

    if (!m_Window->Create(desc))
    {
        Logger::Log::Error("Runtime: Failed to create window");
        return false;
    }

    // The game's InputSystem is the last stage of the chain here: with no chrome
    // layer above it (the host reserves that slot and binds nothing), whatever
    // the HUD declines is gameplay's. Both legs are queried lazily per event.
    //
    // A gamepad does not enter this config: Application::GamepadInputChain
    // answers with the application chain, whose only stage is the same
    // InputSystem, and nothing above it has a gamepad entry to offer a pad to.
    // The day the HUD gains one, the owning application overrides
    // GamepadInputChain with this config, or its pad passes the HUD unseen.
    WindowInputRouterConfig inputCfg{};
    inputCfg.window = m_Window.get();
    inputCfg.getInput = [this]() { return m_Application.GetInputSystem(); };
    inputCfg.getPlaySurface = [this]() { return HudPlaySurface(); };
    WindowInputRouter::BindBasicHandlers(inputCfg);
    m_Window->SetRefreshHandler([this] { m_Application.Tick(); });
    // The close arrives in the event pump between frames, so the loop stops before the next frame.
    m_Window->SetCloseRequestedHandler(
        [this]
        {
            m_Application.RequestExit();
            return false;
        });

    ApplyFullscreenMode(*m_Window, m_Desc.Mode);
    PublishPlaySurface();

    return true;
}

void RuntimeHost::PublishPlaySurface()
{
    Input::InputSystem* input = m_Application.GetInputSystem();
    if (!input || !m_Window)
        return;
    // The game reads the pointer in the window's cursor units, so the play surface is the window's size in
    // them, and its pixels per unit are the framebuffer's pixels per cursor unit.
    int windowWidth = 0;
    int windowHeight = 0;
    m_Window->GetWindowSize(windowWidth, windowHeight);
    float pixelsPerUnit = 1.0f;
    float pixelsPerUnitY = 1.0f;
    m_Window->GetContentScale(pixelsPerUnit, pixelsPerUnitY);
    input->SetPlaySurface({static_cast<float>(windowWidth), static_cast<float>(windowHeight)}, pixelsPerUnit);
}

Settings::PlayerSettingsTargets RuntimeHost::CollectPlayerSettingsTargets()
{
    Settings::PlayerSettingsTargets targets;
    if (auto* rs = m_RenderCtx ? m_RenderCtx->GetRenderServices() : nullptr)
        targets.Renderers.push_back(rs);
    // Borderless and exclusive fullscreen take the monitor's size, so the player sizes only a
    // windowed game.
    if (m_Window && m_Desc.Mode == WindowMode::Windowed)
    {
        targets.GetWindowSize = [this](int& width, int& height)
        { m_Window->GetWindowSize(width, height); };
        targets.SetWindowSize = [this](int width, int height)
        { m_Window->SetWindowSize(width, height); };
    }
    return targets;
}

WindowInputRouterConfig::PlaySurface RuntimeHost::HudPlaySurface() const
{
    WindowInputRouterConfig::PlaySurface surface;
    surface.pointerLocked = m_Window && m_Window->IsCursorLocked();
    if (!m_GameUI)
        return surface;
    surface.gameUi = m_GameUI.get();
    // This window IS the surface, so its pointer is the HUD's: binding the
    // mapping is what puts the HUD on the move, button and wheel chains, and the
    // mapping itself is the client-to-framebuffer scale the HUD lays out at.
    surface.mapGameUiPointer = [this](float clientX, float clientY, float& hudX, float& hudY)
    {
        float scaleX = 1.0f;
        float scaleY = 1.0f;
        if (m_Window)
            m_Window->GetContentScale(scaleX, scaleY);
        MapClientToHudPixels(clientX, clientY, scaleX, scaleY, hudX, hudY);
    };
    return surface;
}

void RuntimeHost::ToggleHdrOutput()
{
    if (!m_Window)
        return;
    m_Desc.HdrEnabled = !m_Desc.HdrEnabled;
    m_RetryOutputAt = {};
    m_HdrRefreshPending = true;
}

void RuntimeHost::RefreshWindowOutput(Rendering::IDevice& device)
{
    int width = 0, height = 0;
    m_Window->GetFramebufferSize(width, height);
    if (width <= 0 || height <= 0)
        return;

    if (std::chrono::steady_clock::now() < m_RetryOutputAt)
        return;
    const int monitor = m_Window->GetActiveMonitorIndex();
    bool primary = false;
    float displayPeak = 0.0f;
    for (const auto& display : Platform::EnumerateMonitors())
    {
        if (display.index == monitor)
        {
            primary = display.primary;
            displayPeak = display.maxLuminance;
            break;
        }
    }
    device.SetHdrDisplayPeakNits(displayPeak);
    const auto request = m_Desc.HdrModeForMonitor(monitor, primary);
    const auto previous = device.GetHdrOutputState();
    const auto previousRequest = previous.enabled ? previous.requestedMode : Rendering::HdrOutputMode::Off;
    // A move can change surface formats at the same framebuffer size, even if the request is unchanged.
    const bool applied = request != previousRequest
        ? device.SetHdrOutputMode(request, &m_Desc.HdrMetadata, m_Desc.HdrBitDepth)
        : !m_MonitorChanged || m_RenderCtx->RecreateWindowTargetSwapchain(static_cast<uint32>(width),
                                                                          static_cast<uint32>(height));
    if (!applied)
    {
        // A surface may be temporarily unavailable while the compositor settles. Keep the pending request.
        m_RetryOutputAt = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        Logger::Log::Warning("Runtime: retrying HDR switch to {} for monitor {} after a display change",
                             Rendering::HdrOutputModeToString(request), monitor);
        return;
    }
    m_HdrRefreshPending = false;
    m_MonitorChanged = false;
    m_RetryOutputAt = {};
    Logger::Log::Info("Runtime: monitor {} HDR requested={} active={} swapchain={}", monitor,
                      Rendering::HdrOutputModeToString(request),
                      Rendering::HdrOutputModeToString(device.GetActiveHdrOutputMode()),
                      Rendering::ToString(device.GetSwapchainTextureFormat()));
}

void RuntimeHost::RecreateSwapchain(int width, int height)
{
    // A minimized window reports zero, which no swapchain can take.
    if (m_RenderCtx && width > 0 && height > 0)
        m_RenderCtx->RecreateWindowTargetSwapchain(static_cast<uint32>(width), static_cast<uint32>(height));
}

void RuntimeHost::FollowFramebufferSize(int width, int height)
{
    // A callback at the size the swapchain already has (a menu or toolbar update, a restore
    // from minimize) would only drain the queues and rebuild for nothing, and can flicker.
    Rendering::IDevice* device = m_RenderCtx ? m_RenderCtx->GetDevice() : nullptr;
    uint32_t currentWidth = 0, currentHeight = 0;
    if (device && device->GetSwapchainSize(currentWidth, currentHeight) &&
        currentWidth == static_cast<uint32_t>(width) && currentHeight == static_cast<uint32_t>(height))
        return;
    RecreateSwapchain(width, height);
}

Rendering::DeviceDesc RuntimeHost::MakeDeviceDesc() const
{
    Rendering::DeviceDesc desc{};
    desc.preferredAPI = Rendering::GraphicsAPI::Auto;
    desc.enableSwapchain = !m_Application.GetConfig().Offscreen;
    desc.pipelineCacheDirectory = ApplicationPaths::GetUserCacheDirectory() / "GameEngine" / "PipelineCache";
    desc.allowFaultInjectionFromEnvironment = m_Desc.AllowFaultInjectionFromEnvironment;
    desc.applicationName = m_Desc.Title;
    desc.vsync = m_Desc.VSync;
    // Device creation can precede the window. Wait for its actual monitor before enabling pinned HDR.
    desc.hdrEnabled = desc.enableSwapchain && m_Desc.HdrEnabled && m_Desc.HdrTargetDisplay == -1;
    desc.hdrMode = m_Desc.HdrMode;
    desc.hdrSwapchainBitDepth = m_Desc.HdrBitDepth;
    desc.hdrTargetDisplay = m_Desc.HdrTargetDisplay;
    desc.hdrStaticMetadata = m_Desc.HdrMetadata;
    desc.enableDebugLayer = Engine::Renderer::ShouldEnableVkValidation();
    return desc;
}

void RuntimeHost::BeginDeviceCreation(JobSystem::JobChannel& channel)
{
    if (m_Application.GetConfig().Headless)
        return;
    assert(!m_RenderCtx && "RuntimeHost::BeginDeviceCreation runs once, before InitRendering");
    m_RenderCtx = std::make_unique<Engine::Renderer::RenderDeviceContext>();
    m_RenderCtx->BeginDeviceCreation(channel, MakeDeviceDesc());
}

Engine::Renderer::RenderDeviceContext* RuntimeHost::GetRenderDeviceContext() const
{
    return m_RenderCtx && m_RenderCtx->IsInitialized() ? m_RenderCtx.get() : nullptr;
}

bool RuntimeHost::InitRendering()
{
    // Headless: no render device. The engine's schedule still runs every frame, with no
    // render services, so physics, pathfinding, animation and script systems tick.
    if (m_Application.GetConfig().Headless)
    {
        auto& engine = EngineCore::GetInstance();
        if (!engine.EnableRenderingLoop(static_cast<Engine::Renderer::IWorldRenderer*>(nullptr)))
        {
            Logger::Log::Error("Runtime: Failed to enable the engine's system schedule");
            return false;
        }
        engine.SetRenderingLoopAutoDrive(true);
        Logger::Log::Info("Runtime: headless, no render device");
        return true;
    }

#if !defined(__EMSCRIPTEN__)
    if (!m_MainThreadQos.IsActive())
        m_MainThreadQos = Platform::ScopedThreadQos::Apply(Platform::ThreadRole::Main);
#endif

    // A context whose device creation began joins its job in Initialize and ignores
    // params.deviceDesc; any other context creates the device from it.
    if (!m_RenderCtx)
        m_RenderCtx = std::make_unique<Engine::Renderer::RenderDeviceContext>();
    Engine::Renderer::RenderDeviceContext::InitParams params{};
    params.deviceDesc = MakeDeviceDesc();
    params.windowHandle = m_Window ? m_Window->GetNativeHandle() : nullptr;

    int fbW = 0, fbH = 0;
    if (m_Window)
        m_Window->GetFramebufferSize(fbW, fbH);
    params.width = static_cast<uint32>(fbW > 0 ? fbW : m_Desc.WindowWidth);
    params.height = static_cast<uint32>(fbH > 0 ? fbH : m_Desc.WindowHeight);
    params.windowTargetChannel = &EngineCore::GetInstance().GetStartupChannel();
    params.createWorldRenderer = true;
    params.worldRendererId = m_Desc.WorldRenderer;
    params.customWorldRendererFactory = m_Desc.WorldRendererFactory;

    if (!m_RenderCtx->Initialize(params))
    {
        Logger::Log::Error("Runtime: Failed to initialize RenderDeviceContext");
        return false;
    }
    if (m_Window)
    {
        m_HdrRefreshPending = m_Desc.HdrEnabled;
        m_Window->SetMonitorChangedHandler([this](int) {
            m_MonitorChanged = true;
            m_RetryOutputAt = {};
        });
        // The swapchain follows the framebuffer. A Vulkan surface may report the resize at acquire
        // or at present, or not until later, and a browser canvas never does; until then the host
        // would render at the old size into the resized window.
        m_Window->SetFramebufferSizeHandler(
            [this](int width, int height)
            {
                PublishPlaySurface();
                FollowFramebufferSize(width, height);
            });
    }

    auto* worldRenderer = m_RenderCtx->GetWorldRenderer();
    if (!worldRenderer)
    {
        Logger::Log::Error("Runtime: IWorldRenderer was not created");
        return false;
    }
    auto* rs = m_RenderCtx->GetRenderServices();
    if (rs)
        m_HostViews = std::make_unique<HostViews>(*rs);

    // Enable the engine-managed rendering loop for the active world renderer.
    auto& engine = EngineCore::GetInstance();
    if (!engine.EnableRenderingLoop(worldRenderer))
    {
        Logger::Log::Error("Runtime: Failed to enable engine-managed rendering loop");
        return false;
    }
    engine.SetRenderingLoopAutoDrive(true);

    if (!rs)
        return true;

    // The host owns BeginFrame / BuildFrameGraph / blit / Present in Render().
    // Keep ECS housekeeping (extraction, batch keys, buffer finalize) in the loop
    // but skip the system's own BuildFrameGraph so we don't double-schedule passes.
    if (auto* loop = engine.GetRenderingLoop())
    {
        if (auto* sm = loop->GetSystemManager())
        {
            if (auto* rgBuild = sm->GetSystem<Engine::Renderer::RenderGraphBuildSystem>())
                rgBuild->SetSkipFrameGraphBuild(true);
        }
    }

    // The project's authored LOD selection settings, cooked into game.config
    // (a runtime has no project settings file to read). Applied before any
    // mesh registers, so every row derives under the shipped mode rather than
    // being re-derived by a later switch. The editor performs the same total
    // apply on project open.
    m_Desc.LodSelection.ApplyTo(*rs);
    // Read the renderer back rather than echoing the config: echoing would
    // print the same line if the apply were a no-op.
    Logger::Log::Info(
        "Runtime: Applied LOD selection settings (mode={}, errorBudgetPx={}, skinnedBudgetScale={})",
        Rendering::ToString(rs->GetMeshGPURegistry().GetLodSelectionMode()),
        rs->GetLODErrorBudgetPx(), rs->GetLODSkinnedBudgetScale());

    // Engine-wide AA + render scale, cooked into game.config the same way.
    // Cameras with mode Default inherit these; per-camera overrides still win.
    m_Desc.RenderQuality.ApplyTo(*rs);
    m_Desc.VirtualMaterials.ApplyTo(*rs, engine.GetResolvedAssetRoot());
    m_Desc.SurfaceBlend.ApplyToRuntime(*rs);
    std::string sortingError;
    if (!Rendering::SortingLayers::SetCurrent(m_Desc.SortingLayers, sortingError))
        Logger::Log::Error("Runtime sorting layers: {}", sortingError);
    Logger::Log::Info(
        "Runtime: Applied render quality settings (aaMode={}, msaa={} sample(s), renderScale={})",
        static_cast<uint32_t>(rs->GetDefaultAntiAliasingMode()), rs->GetDefaultMSAASampleCount(),
        rs->GetDefaultRenderScale());

    // The values just applied, the LOD budget above and the window size are the player
    // settings' shipped values.
    Settings::PlayerDisplaySettings shippedDisplay;
    shippedDisplay.WindowWidth = m_Desc.WindowWidth;
    shippedDisplay.WindowHeight = m_Desc.WindowHeight;
    const Engine::Renderer::AntiAliasingDeviceCaps caps = rs->GetAntiAliasingDeviceCaps();
    auto& playerSettings = engine.GetPlayerSettings();
    Settings::PlayerSettingsHost::SetShippedValues(
        playerSettings,
        Settings::PlayerSettingsHost::QualityFromProjectSettings(
            m_Desc.RenderQuality, rs->GetLODErrorBudgetPx(), caps, &m_Desc.VirtualMaterials),
        shippedDisplay, caps);
    Settings::PlayerSettingsHost::SetTargets(playerSettings,
                                             [this] { return CollectPlayerSettingsTargets(); });

    return true;
}

Engine::Renderer::PipelineResolveFailure RuntimeHost::LoadRenderPipeline()
{
    // Headless: nothing renders, so there is no pipeline to resolve.
    if (m_Application.GetConfig().Headless)
        return Engine::Renderer::PipelineResolveFailure::None;
    if (!m_RenderCtx || !m_RenderCtx->GetWorldRenderer())
        return Engine::Renderer::PipelineResolveFailure::LoadFailed;
    auto* rs = m_RenderCtx->GetRenderServices();
    if (!rs)
        return Engine::Renderer::PipelineResolveFailure::None;

    // Without the key the host renders with the engine's default pipeline,
    // the one the editor renders with.
    const std::filesystem::path requested = !m_Desc.RenderPipeline.empty()
                                                ? std::filesystem::path(m_Desc.RenderPipeline)
                                                : rs->Spine().GetActiveRenderPipelinePath();
    const Engine::Renderer::PipelineResolveResult result = rs->Spine().ResolveActiveRenderPipelineNow(requested);
    if (result.Failure != Engine::Renderer::PipelineResolveFailure::None)
    {
        Logger::Log::Error("Runtime: cannot start: the {}.", result.Message);
        return result.Failure;
    }
    Logger::Log::Info("Runtime: render pipeline '{}' applied", requested.generic_string());
    return Engine::Renderer::PipelineResolveFailure::None;
}

namespace
{
void ReleaseSceneRecipes(EngineCore& engine, ECS::World& world)
{
    auto* loop = engine.GetRenderingLoop();
    auto* systems = loop ? loop->GetSystemManager() : nullptr;
    if (auto* recipes = systems ? systems->GetSystem<SplineRecipes::SplineRecipeSystem>() : nullptr)
        recipes->ReleaseSceneScoped(world);
}
} // namespace

void RuntimeHost::EnsureCamera(ECS::World& world)
{
    if (Engine::Renderer::FindActiveCamera(world))
        return;

    // Projection settings come from Components::Camera's own defaults so the
    // fallback cannot drift from them; only the placement is chosen here.
    Components::Camera cam{};
    Components::Transform xf{};
    // Default camera at (0, 2, -5) looking forward (+Z)
    xf.Position = Mathematics::WorldPosition{0.0, 2.0, -5.0};
    world.Create(cam, xf);
    Logger::Log::Info("Runtime: Created default camera (no camera found in scene)");
}

RuntimeFrameResult RuntimeHost::Render(float deltaTime)
{
    const RuntimeFrameResult result = RenderHostFrame(deltaTime);
    if (m_HostViews)
        m_HostViews->EndFrame();
    return result;
}

RuntimeFrameResult RuntimeHost::RenderHostFrame(float deltaTime)
{
    // A device job that InitRendering has not joined yet is not usable.
    if ((!m_Window && !m_Application.GetConfig().Offscreen) || !GetRenderDeviceContext())
        return RuntimeFrameResult::NoRenderDevice;
    auto* worldRenderer = m_RenderCtx->GetWorldRenderer();
    auto* rs = m_RenderCtx->GetRenderServices();
    auto* device = m_RenderCtx->GetDevice();
    if (!worldRenderer || !device)
        return RuntimeFrameResult::NoRenderDevice;

    // Drive the device-loss rebuild retry every tick (the editor does this in its
    // render loop; the host must too, or the retry starves). On the terminal Failed
    // state the frame is not rendered and the owner's OnDeviceFailed decides what
    // the session does. On this driver a real TDR is unrecoverable in-process — a
    // relaunched process gets a fresh, working device.
    device->TickDeviceRecovery();
    if (device->GetDeviceHealth() == Rendering::DeviceHealth::Failed)
    {
        if (m_Hooks.OnDeviceFailed)
            m_Hooks.OnDeviceFailed();
        return RuntimeFrameResult::DeviceFailed;
    }
    // The window's swapchain is created on a start-up job; its failure fails the start.
    if (device->HasWindowTargetCreationFailed(m_RenderCtx->GetWindowTarget()))
    {
        Logger::Log::Error("Runtime: Failed to initialize RenderDeviceContext");
        m_Application.SetExitCode(Application::kInitializeFailedExitCode);
        m_Application.RequestExit();
        return RuntimeFrameResult::WindowTargetFailed;
    }

    auto& engine = EngineCore::GetInstance();
    auto* world = engine.GetPrimaryWorld();

    // Activate the window's swapchain target and begin the frame.
    if (!m_RenderCtx->ActivateWindowTarget())
        return RuntimeFrameResult::WindowTargetNotActive;
    if (m_HdrRefreshPending || m_MonitorChanged)
        RefreshWindowOutput(*device);
    if (!device->BeginFrame())
        return RuntimeFrameResult::DeviceSkippedFrame;

    int fbW = static_cast<int>(m_Desc.WindowWidth), fbH = static_cast<int>(m_Desc.WindowHeight);
    if (m_Window)
        m_Window->GetFramebufferSize(fbW, fbH);
    const uint32_t w = fbW > 0 ? static_cast<uint32_t>(fbW) : 1u;
    const uint32_t h = fbH > 0 ? static_cast<uint32_t>(fbH) : 1u;
    // Read every frame: a move to a screen of another density changes the world's scale on this frame.
    // Each supported platform scales both axes by one factor, so X is the density.
    if (!rs)
    {
        if (m_ViewId == 0)
            m_ViewId = worldRenderer->CreateView("RuntimeHost View");
        RenderCustomWorldRendererFrameRG(*worldRenderer, *device, world, w, h,
                                         ColorLinear(0.02f, 0.02f, 0.02f, 1.0f), deltaTime);
        if (m_Application.GetConfig().Offscreen)
            device->FinalizeFrame();
        else
            device->Present();
        return RuntimeFrameResult::Rendered;
    }

    float densityX = 1.0f;
    float densityY = 1.0f;
    if (m_Window)
        m_Window->GetContentScale(densityX, densityY);
    rs->SetPixelDensity(densityX);
#if !defined(__EMSCRIPTEN__)
    UpdateThermalGovernor(*rs);
#endif

    // Letterboxed cameras clear to black so the bars read as bars, not as a
    // dim scene background.
    bool useBlackClear = false;
    // Recorded views replace the active camera. One view of the whole canvas is the host's own view: the
    // frame is the frame of a host with no records. Any other set of views composites.
    const HostViewRecord* singleView = m_HostViews ? m_HostViews->SingleCanvasView(w, h) : nullptr;
    const bool composited = world && m_HostViews && m_HostViews->HasRecords() && !singleView;
    if (composited)
    {
        m_HostViews->PrepareViews(*world, w, h);
        // The host's own view draws nothing while recorded views replace it: no culling and no draw lists.
        if (m_ViewId != 0)
            rs->Views().SetViewRenderLayerMask(m_ViewId, Rendering::RenderLayerMask::None());
    }
    // Find the active ECS camera and set up the view BEFORE allocating render
    // targets: a smooth pixel-perfect camera renders into an offscreen RT sized
    // to its (reference + 2-texel border) resolution rather than the window, and
    // a dedicated upscale pass blits that to the swapchain. ApplyActiveCameraAspect
    // publishes that per-view state, which we read back to size the targets.
    if (world && !composited)
    {
        auto activeCam = singleView ? Engine::Renderer::FindCamera(*world, singleView->Camera)
                                    : Engine::Renderer::FindActiveCamera(*world);

        if (activeCam)
        {
            m_WarnedNoCamera = false;
            if (m_CameraId == 0)
                m_CameraId = rs->Views().AllocateCamera("RuntimeHost.Camera");
            if (m_ViewId == 0)
                m_ViewId = rs->Views().AllocateView("RuntimeHost View", m_CameraId);
            else
                rs->Views().SetViewCamera(m_ViewId, m_CameraId);

            const Engine::Renderer::GameCameraViewState cameraState = Engine::Renderer::ApplyGameCameraToView(
                *rs, m_ViewId, m_CameraId, *activeCam, world->GetWorldId(), w, h);
            m_ViewSampleCount = cameraState.SampleCount;
            m_IncludeUIInPostProcessing = cameraState.IncludeUIInPostProcessing;
            useBlackClear = cameraState.Letterboxed;
            if (singleView && singleView->Layers)
                rs->Views().SetViewRenderLayerMask(m_ViewId, *singleView->Layers);
        }
        else if (engine.GetSceneLoader().IsLoading())
        {
            // The scene that loads can bring the camera: the world is checked when the load ends.
            m_WarnedNoCamera = false;
        }
        else if (!m_WarnedNoCamera &&
                 (!rs->HasExternalRuntimePresentCallback() || rs->IsRuntimeExternalPresentManagedByEditor()))
        {
            m_WarnedNoCamera = true;
            Logger::Log::Warning("Runtime: no enabled Camera in the scene — nothing will be drawn");
        }
    }

    // RenderGraph immediate-mode frame driver. The host declares no
    // pixel-perfect upscale — only the editor Game View does. A port that adds
    // one must state its source's space to AddPixelPerfectUpscalePassRG: on the
    // SDR HUD chain below that source holds sRGB-encoded bytes, not linear.
    ColorLinear clear = useBlackClear ? ColorLinear(0, 0, 0, 1) : ColorLinear(0.02f, 0.02f, 0.02f, 1);
    if (singleView)
        clear = singleView->Clear.value_or(ColorLinear(0.0f, 0.0f, 0.0f, 0.0f));
    const bool hasExternalPresent =
        rs->HasExternalRuntimePresentCallback() && !rs->IsRuntimeExternalPresentManagedByEditor();
    if (m_ViewId != 0 || composited || hasExternalPresent)
        RenderFrameRG(*rs, *device, w, h, clear, composited, deltaTime);

    // Present MUST follow a successful BeginFrame to return the swapchain image.
    if (m_Application.GetConfig().Offscreen)
        device->FinalizeFrame();
    else
        device->Present();
    return RuntimeFrameResult::Rendered;
}

void RuntimeHost::RenderFrameRG(Engine::Renderer::RenderServices& rs,
                                Rendering::IDevice& device, uint32_t w, uint32_t h,
                                const ColorLinear& clearColor, bool composited, float deltaTime)
{
    using namespace Rendering;

    if (!m_RenderGraphStream.Frame)
        m_RenderGraphStream = RenderGraph::MakeWindowRGFrame(device);
    // Contract: AFTER IDevice::BeginFrame (the profiling resolve reads the
    // slot whose GPU work is complete once BeginFrame returns).
    m_RenderGraphStream.Frame->BeginFrame(m_RGFrameIndex++);

    if (!composited && m_ViewId != 0)
    {
        Rendering::ViewClearConfig clear{};
        clear.clearColor = true;
        clear.clearColorValue = clearColor;
        clear.clearDepth = true;
        clear.clearDepthValue = Rendering::ReverseZ::kClearFar;
        rs.Views().SetViewClearConfig(m_ViewId, clear);

        // Forward+ directional/ambient lighting reads the per-view LightUBO —
        // populate it before the spine declares the passes that read it.
        rs.WriteViewLightBuffer(m_ViewId);
    }

    // Game UI: reconcile the UIDocument set BEFORE the spine declares. Two of this
    // frame's decisions read the result — whether a ready Fullscreen menu already owns
    // the target (below) and whether the frame's blend-space topology needs the HUD
    // chain (#767 slice iii) — and both have to be known before any pass exists.
    if (!m_GameUI)
    {
        m_GameUI = GameUIHost::CreateForHost(
            &device, &EngineCore::GetInstance().GetAssetManager(),
            &EngineCore::GetInstance().GetJobSystem(),
            // Default HUD font from the project asset root (Assets/Fonts/Roboto-Regular.ttf), or
            // the copy staged with the runtime when the project has none. The host owns its
            // FinalColor target.
            EngineCore::GetInstance().GetResolvedAssetRoot(), /*neverClearTarget=*/false);
        m_GameUI->GetUIManager()->SetScaleSettings(m_Desc.UIScale);
    }
    GameUI::SetHost(m_GameUI.get());
    m_GameUI->SetWorldSpaceRenderServices(&rs);
    m_GameUI->SetWorldSpaceCameraId(m_CameraId);
    const bool hasHudDocuments =
        m_GameUI->SyncDocuments(EngineCore::GetInstance().GetPrimaryWorld());
    const bool sceneCoveredByUI = m_GameUI->CoversTargetOpaque();
    // A composited frame whose views all draw into render targets presents nothing: on the web the window keeps its
    // last image; natively the frame leaves its acquired image unwritten.
    const bool presents = !composited || sceneCoveredByUI || m_HostViews->HasCanvasView();
    const TextureFormat presentedFormat = m_Application.GetConfig().Offscreen ? TextureFormat::BGRA8_UNORM
        : device.GetWindowTargetSwapchainFormat(m_RenderCtx->GetWindowTarget());
    RenderGraph::RGTexture backbuffer{};
    if (presents && m_Application.GetConfig().Offscreen)
    {
        // Keep the terminal pass live even though no display consumes its pixels.
        constexpr auto usage = static_cast<uint32_t>(TextureUsage::RenderTarget) |
                               static_cast<uint32_t>(TextureUsage::TransferSrc);
        backbuffer = m_RenderGraphStream.Frame->CreateTexture(
            "OffscreenOutput", Engine::Renderer::Pipeline::MakeViewTargetDescRG(
                "OffscreenOutput", w, h, presentedFormat, usage, 1u));
        m_RenderGraphStream.Frame->MarkOutput(backbuffer);
        if (m_RGFrameIndex == 1)
        {
            const auto api = device.GetAPI();
            const char* backend = api == GraphicsAPI::Metal ? "Metal" :
                                  api == GraphicsAPI::Vulkan ? "Vulkan" : "Other";
            Logger::Log::Info("Runtime: Offscreen output {}x{} backend={} format=BGRA8_UNORM", w, h, backend);
        }
    }
    else if (presents)
        backbuffer = m_RenderGraphStream.Frame->ImportBackbuffer();

    const float debandLsb = Engine::Renderer::ResolveViewDebandThresholdLsb(&rs);
    if (device.BuildsPipelineRequestsOffCallingThread())
    {
        Engine::Renderer::RequestViewFinalizePipelineAhead(&device, Rendering::TextureFormat::R16G16B16A16_FLOAT);
        if (backbuffer.IsValid())
        {
            const Rendering::TextureFormat bbFormat =
                presentedFormat != Rendering::TextureFormat::Unknown
                    ? presentedFormat
                    : device.GetSwapchainTextureFormat();
            if (bbFormat != Rendering::TextureFormat::Unknown)
            {
                Rendering::PipelineFormatKey bbFormats{};
                bbFormats.ColorFormats[0] = bbFormat;
                bbFormats.ColorCount = 1u;
                bbFormats.RasterizationSamples = 1u;
                Rendering::Passes::RequestSRGBEncodePipeline(device, bbFormats);
            }
        }
    }

    RenderGraph::RGTexture presentSrc{};
    auto finalizeInput = Rendering::Passes::FinalizeInputSpace::Linear;
    Engine::Renderer::RenderServices::PipelineOutputRG out{};

    bool usedExternalRuntimePresent = false;
    if (!sceneCoveredByUI && !rs.IsRuntimeExternalPresentManagedByEditor() &&
        rs.HasExternalRuntimePresentCallback())
    {
        const Engine::Renderer::RenderServices::ExternalRuntimePresentResult ext =
            rs.InvokeExternalRuntimePresent(*m_RenderGraphStream.Frame, w, h);
        if (ext.Active && ext.Color.IsValid())
        {
            presentSrc = ext.Color;
            finalizeInput = ext.IsEncodedSrgb
                                ? Rendering::Passes::FinalizeInputSpace::EncodedSrgb
                                : Rendering::Passes::FinalizeInputSpace::Linear;
            usedExternalRuntimePresent = true;
            if (hasHudDocuments && m_UiCompositedFrame != m_RenderGraphStream.Frame->FrameIndex())
            {
                const auto& uiDesc = m_RenderGraphStream.Frame->Graph().ResourceDesc(presentSrc.Id);
                const auto uiSpace = UI::UITargetSpace::ForPipelineOutput(
                    ext.IsEncodedSrgb ? UI::UITextureSpace::SdrFinalized() : rs.GetPipelineOutputSpaceRG(),
                    device.GetActiveHdrOutputMode());
                m_GameUI->UpdateAndRender(*m_RenderGraphStream.Frame, presentSrc, uiSpace,
                                          uiDesc.Width, uiDesc.Height);
            }
        }
    }

    if (!usedExternalRuntimePresent && (m_ViewId != 0 || composited || sceneCoveredByUI))
    {
        // The host view's window-size targets at the view's own sample count; under MSAA the resolve is the sampleable
        // FinalColor of every blueprint. A composited frame without a covering menu draws only the recorded views.
        Engine::Renderer::Pipeline::ViewTargetsRG vt{};
        if (!composited || sceneCoveredByUI)
            vt = Engine::Renderer::Pipeline::ImportViewTargetsRG(
                *m_RenderGraphStream.Frame, m_ViewId, {"RuntimeHost.Color", "RuntimeHost.Depth", "RuntimeHost.Resolve"},
                w, h, m_ViewSampleCount, device.GetCapabilities().preferredDepthAndStencilFormat);

        Engine::Renderer::RenderServices::FrameGraphBuildParamsRG params{};
        if (composited && !sceneCoveredByUI)
            m_HostViews->DeclareTargets(*m_RenderGraphStream.Frame, params);
        else if (!sceneCoveredByUI)
            params.ViewTargets = std::span<const Engine::Renderer::Pipeline::ViewTargetsRG>(&vt, 1);
        params.BuildWorldDrawListsIfReady = false; // the ECS loop builds keys during Update
        params.DeltaTime = deltaTime;
        if (auto* pipeline = rs.Spine().PipelineInstanceForFrame(*m_RenderGraphStream.Frame))
        {
#if defined(__EMSCRIPTEN__)
            pipeline->SetCollectDeclareTimes(false);
#endif
            if (hasHudDocuments && m_IncludeUIInPostProcessing)
            {
                const std::weak_ptr<uint8_t> lifetime = m_UiPostProcessLifetime;
                pipeline->SetBeforePostProcessCallback(this, [this, lifetime, hasHudDocuments](
                    Engine::Renderer::Pipeline::ViewDeclare& d) {
                    if (lifetime.expired() || !hasHudDocuments || !m_IncludeUIInPostProcessing ||
                        d.View.id != m_ViewId || !d.ViewColor.IsValid() ||
                        m_UiCompositedFrame == d.Frame.FrameIndex())
                        return;
                    auto* services = EngineCore::GetInstance().GetRenderServices();
                    auto* dev = services ? services->GetDevice() : nullptr;
                    if (!dev)
                        return;
                    const auto& desc = d.Frame.Graph().ResourceDesc(d.ViewColor.Id);
                    if (desc.SampleCount > 1)
                        return;
                    m_GameUI->UpdateAndRender(d.Frame, d.ViewColor,
                        UI::UITargetSpace::ForPipelineOutput(services->GetPipelineOutputSpaceRG(),
                                                             dev->GetActiveHdrOutputMode()),
                        desc.Width, desc.Height);
                    m_UiCompositedFrame = d.Frame.FrameIndex();
                });
            }
            else
            {
                pipeline->SetBeforePostProcessCallback(this, {});
            }
        }
        rs.Spine().BuildFrameGraph(*m_RenderGraphStream.Frame, params);

        if (sceneCoveredByUI)
        {
            out.Out = vt.Resolve.IsValid() ? vt.Resolve : vt.Color;
            out.Physical = m_RenderGraphStream.Frame->PhysicalTexture(out.Out);
        }
        else if (composited)
        {
            out.Out = m_HostViews->CanvasImage(*m_RenderGraphStream.Frame);
        }
        else
        {
            out = rs.GetPipelineOutputRG(*m_RenderGraphStream.Frame, m_ViewId);
        }

        presentSrc = out.Out;
        if (out.Out.IsValid())
        {
            const Engine::Renderer::ViewFinalizeResult view =
                Engine::Renderer::DeclareViewFinalize(*m_RenderGraphStream.Frame, out.Out,
                                                      backbuffer.IsValid() ? backbuffer : out.Out,
                                                      rs.GetPipelineOutputSpaceRG(), "RuntimeHost",
                                                      debandLsb, presentedFormat,
                                                      /*hostRefusal=*/false);
            if (view.Step.has_value())
            {
                presentSrc = view.Image;
                finalizeInput = Rendering::Passes::FinalizeInputSpace::EncodedSrgb;
            }
            if (hasHudDocuments && m_UiCompositedFrame != m_RenderGraphStream.Frame->FrameIndex())
            {
                const auto& uiDesc = m_RenderGraphStream.Frame->Graph().ResourceDesc(view.Image.Id);
                m_GameUI->UpdateAndRender(*m_RenderGraphStream.Frame, view.Image,
                                          UI::UITargetSpace::ForPipelineOutput(
                                              view.Space, device.GetActiveHdrOutputMode()),
                                          uiDesc.Width, uiDesc.Height);
            }
        }
    }

    // The composite hook: the owner reads the composited image back, or derives its
    // own image from it, before the terminal encode. A readback of presentSrc holds
    // encoded bytes on the SDR HUD chain and the pipeline's stamped space otherwise —
    // stated, never inferred from the RGBA16F format, so a PNG conversion does not
    // apply a second OETF.
    RuntimeFrameReadback readback(
        *m_RenderGraphStream.Frame, device,
        {.PresentSrc = presentSrc,
         .PresentInput = finalizeInput,
         .PresentSpace = finalizeInput == Rendering::Passes::FinalizeInputSpace::EncodedSrgb
                             ? UI::UITextureSpace::SrgbAuthored()
                             : rs.GetPipelineOutputSpaceRG(),
         .PresentedFormat = presentedFormat,
         .DebandThresholdLsb = debandLsb});
    if (m_Hooks.OnFrameComposited)
        m_Hooks.OnFrameComposited(readback);

    if (presentSrc.IsValid() && backbuffer.IsValid())
    {
        // presentSrc carries the HUD, blended under GameUIHost's declared target
        // space; finalizeInput states what its bytes hold (encoded on the SDR
        // HUD chain, linear otherwise) so the terminal never applies a second
        // OETF. The quantizer is the shared transfer decision at its degenerate
        // point — source step and destination are the same swapchain — so on the
        // HUD chain it answers None (the values already sit on the swapchain's
        // step; the pass degenerates to a transfer and the HUD reaches the
        // screen byte-clean) and on the linear chain Destination (this pass
        // still owns the OETF and the step).
        const auto& presentDesc = m_RenderGraphStream.Frame->Graph().ResourceDesc(presentSrc.Id);
        const auto& backbufferDesc = m_RenderGraphStream.Frame->Graph().ResourceDesc(backbuffer.Id);
        const bool externalRescale =
            usedExternalRuntimePresent &&
            (presentDesc.Width != backbufferDesc.Width || presentDesc.Height != backbufferDesc.Height);
        const auto terminalQuantizer = externalRescale
            ? Rendering::Passes::FinalizeQuantizer::Destination
            : Rendering::Passes::SelectTransferQuantizer(
                  finalizeInput == Rendering::Passes::FinalizeInputSpace::EncodedSrgb, presentedFormat,
                  presentedFormat);
        const bool terminalOwnsStep =
            terminalQuantizer != Rendering::Passes::FinalizeQuantizer::None;
        Rendering::Passes::AddSRGBEncodePassRG(
            *m_RenderGraphStream.Frame, presentSrc, backbuffer,
            {.InputSpace = finalizeInput,
             .Quantizer = terminalQuantizer,
             .VolumeDebandThresholdLsb = terminalOwnsStep ? debandLsb : 0.0f,
             // Inert on the SDR HUD chain (None filters nothing); live on the
             // linear chain, where this pass owns the screen's only quantize.
             .DitherPhase = Rendering::Passes::ScreenDitherPhase(m_RenderGraphStream.Frame->FrameIndex())});
    }
    // The error names a frame that had a backbuffer to present and no FinalColor to put in it: a frame that
    // presents nothing by design (every view draws into a render target) logs nothing, and the latch stays for a
    // real failure.
    else if (presents && !m_WarnedNoOutput)
    {
        Logger::Log::Error(
            "Runtime(RenderGraph): no FinalColor output for view {} — nothing reaches the swapchain",
            m_ViewId);
        m_WarnedNoOutput = true;
    }

    const uint64_t submittedFramesBefore = m_RenderGraphStream.Frame->SubmittedFrameCount();
    m_RenderGraphStream.Frame->Execute();
    Engine::Renderer::NotifyRenderGraphExecution(*m_RenderGraphStream.Frame, submittedFramesBefore, &rs.Spine());

    // GE_RG_DIAG=1: a pass dump and per-pass GPU timings.
    if (m_RenderGraphDiagnostics && m_RGFrameIndex == 2)
        m_RenderGraphStream.Frame->SetProfilingEnabled(true);
    if (m_RenderGraphDiagnostics && (m_RGFrameIndex % 120) == 10)
    {
        const auto& g = m_RenderGraphStream.Frame->Graph();
        fprintf(stderr, "[RGDiag] frame=%llu passes=%zu live=%zu finalColor=%u bb=%u\n",
                static_cast<unsigned long long>(m_RGFrameIndex), g.PassCount(),
                g.LivePassCount(), out.Out.IsValid() ? out.Out.Id : 0xFFFFFFFFu,
                backbuffer.IsValid() ? backbuffer.Id : 0xFFFFFFFFu);
        for (const auto& t : m_RenderGraphStream.Frame->LastFrameProfiling().Passes)
            fprintf(stderr, "[RGDiag]   gpu span '%s' = %.4fms%s (cpu %.4fms)\n", t.Name,
                    static_cast<double>(t.GpuSpanMs), t.SpanShared ? " (shared encoder)" : "",
                    static_cast<double>(t.CpuMs));
        fflush(stderr);
    }
}

void RuntimeHost::RenderCustomWorldRendererFrameRG(Engine::Renderer::IWorldRenderer& worldRenderer,
                                                   Rendering::IDevice& device, ECS::World* world,
                                                   uint32_t w, uint32_t h,
                                                   const ColorLinear& clearColor, float deltaTime)
{
    using namespace Rendering;

    if (!m_RenderGraphStream.Frame)
        m_RenderGraphStream = RenderGraph::MakeWindowRGFrame(device);
    const uint64_t frameIndex = m_RGFrameIndex++;
    m_RenderGraphStream.Frame->BeginFrame(frameIndex);

    if (!m_GameUI)
    {
        m_GameUI = GameUIHost::CreateForHost(
            &device, &EngineCore::GetInstance().GetAssetManager(),
            &EngineCore::GetInstance().GetJobSystem(),
            EngineCore::GetInstance().GetResolvedAssetRoot(), /*neverClearTarget=*/false);
        m_GameUI->GetUIManager()->SetScaleSettings(m_Desc.UIScale);
    }
    GameUI::SetHost(m_GameUI.get());
    m_GameUI->SetWorldSpaceCameraId(m_CameraId);
    const bool hasHudDocuments = m_GameUI->SyncDocuments(world);

    const TextureFormat presentedFormat = m_Application.GetConfig().Offscreen
        ? TextureFormat::BGRA8_UNORM
        : device.GetWindowTargetSwapchainFormat(m_RenderCtx->GetWindowTarget());
    RenderGraph::RGTexture backbuffer{};
    if (m_Application.GetConfig().Offscreen)
    {
        constexpr auto usage = static_cast<uint32_t>(TextureUsage::RenderTarget) |
                               static_cast<uint32_t>(TextureUsage::TransferSrc);
        backbuffer = m_RenderGraphStream.Frame->CreateTexture(
            "OffscreenOutput", Engine::Renderer::Pipeline::MakeViewTargetDescRG(
                "OffscreenOutput", w, h, presentedFormat, usage, 1u));
        m_RenderGraphStream.Frame->MarkOutput(backbuffer);
    }
    else
    {
        backbuffer = m_RenderGraphStream.Frame->ImportBackbuffer();
    }

    if (device.BuildsPipelineRequestsOffCallingThread())
    {
        Engine::Renderer::RequestViewFinalizePipelineAhead(&device, TextureFormat::R16G16B16A16_FLOAT);
        if (backbuffer.IsValid())
        {
            const TextureFormat bbFormat = presentedFormat != TextureFormat::Unknown
                                               ? presentedFormat
                                               : device.GetSwapchainTextureFormat();
            if (bbFormat != TextureFormat::Unknown)
            {
                PipelineFormatKey bbFormats{};
                bbFormats.ColorFormats[0] = bbFormat;
                bbFormats.ColorCount = 1u;
                bbFormats.RasterizationSamples = 1u;
                Passes::RequestSRGBEncodePipeline(device, bbFormats);
            }
        }
    }

    Engine::Renderer::ViewRenderRequest request{};
    request.View = m_ViewId;
    request.World = world;
    request.Width = w;
    request.Height = h;
    request.SampleCount = 1u;
    request.ClearColor = clearColor;

    const Engine::Renderer::FrameRenderContext renderContext{deltaTime, frameIndex};
    const std::span<const Engine::Renderer::ViewRenderOutput> outputs =
        worldRenderer.RenderViews(*m_RenderGraphStream.Frame,
                                  std::span<const Engine::Renderer::ViewRenderRequest>(&request, 1),
                                  renderContext);

    RenderGraph::RGTexture renderedColor{};
    UI::UITextureSpace outputSpace = UI::UITextureSpace::DisplayLinearSdr();
    if (!outputs.empty())
    {
        renderedColor = outputs[0].FinalColor;
        outputSpace = outputs[0].ColorSpace;
    }

    RenderGraph::RGTexture presentSrc = renderedColor;
    auto finalizeInput = Passes::FinalizeInputSpace::Linear;
    if (renderedColor.IsValid())
    {
        const Engine::Renderer::ViewFinalizeResult view = Engine::Renderer::DeclareViewFinalize(
            *m_RenderGraphStream.Frame, renderedColor,
            backbuffer.IsValid() ? backbuffer : renderedColor,
            outputSpace, "RuntimeHost", /*debandThresholdLsb=*/0.0f, presentedFormat,
            /*hostRefusal=*/false);
        if (view.Step.has_value())
        {
            presentSrc = view.Image;
            finalizeInput = Passes::FinalizeInputSpace::EncodedSrgb;
        }
        if (hasHudDocuments && m_UiCompositedFrame != m_RenderGraphStream.Frame->FrameIndex())
        {
            const auto& uiDesc = m_RenderGraphStream.Frame->Graph().ResourceDesc(view.Image.Id);
            m_GameUI->UpdateAndRender(
                *m_RenderGraphStream.Frame, view.Image,
                UI::UITargetSpace::ForPipelineOutput(view.Space, device.GetActiveHdrOutputMode()),
                uiDesc.Width, uiDesc.Height);
        }
    }

    RuntimeFrameReadback readback(
        *m_RenderGraphStream.Frame, device,
        {.PresentSrc = presentSrc,
         .PresentInput = finalizeInput,
         .PresentSpace = finalizeInput == Passes::FinalizeInputSpace::EncodedSrgb
                             ? UI::UITextureSpace::SrgbAuthored()
                             : outputSpace,
         .PresentedFormat = presentedFormat,
         .DebandThresholdLsb = 0.0f});
    if (m_Hooks.OnFrameComposited)
        m_Hooks.OnFrameComposited(readback);

    if (presentSrc.IsValid() && backbuffer.IsValid())
    {
        const auto terminalQuantizer = Passes::SelectTransferQuantizer(
            finalizeInput == Passes::FinalizeInputSpace::EncodedSrgb, presentedFormat,
            presentedFormat);
        Passes::AddSRGBEncodePassRG(
            *m_RenderGraphStream.Frame, presentSrc, backbuffer,
            {.InputSpace = finalizeInput,
             .Quantizer = terminalQuantizer,
             .VolumeDebandThresholdLsb = 0.0f,
             .DitherPhase = Passes::ScreenDitherPhase(m_RenderGraphStream.Frame->FrameIndex())});
    }
    else if (!m_WarnedNoOutput)
    {
        Logger::Log::Error(
            "Runtime(CustomWorldRenderer): no FinalColor output for view {} — nothing reaches the swapchain",
            m_ViewId);
        m_WarnedNoOutput = true;
    }

    const uint64_t submittedFramesBefore = m_RenderGraphStream.Frame->SubmittedFrameCount();
    m_RenderGraphStream.Frame->Execute();
    Engine::Renderer::NotifyRenderGraphExecution(*m_RenderGraphStream.Frame, submittedFramesBefore,
                                                   nullptr);
    if (m_RenderGraphStream.Frame->SubmittedFrameCount() != submittedFramesBefore)
    {
        worldRenderer.OnFrameSubmitted(*m_RenderGraphStream.Frame,
                                       m_RenderGraphStream.Frame->SubmissionToken());
    }
}

#if !defined(__EMSCRIPTEN__)
void RuntimeHost::UpdateThermalGovernor(Engine::Renderer::RenderServices& rs)
{
    if (rs.GetDynamicResolutionMode() != Engine::Renderer::DynamicResolutionMode::Dynamic)
    {
        m_NextThermalSampleAt = {};
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    if (m_NextThermalSampleAt != std::chrono::steady_clock::time_point{} &&
        now < m_NextThermalSampleAt)
    {
        return;
    }
    m_NextThermalSampleAt = now + std::chrono::seconds(1);

    Platform::ThermalSample sample{};
    if (!Platform::SamplePlatformThermal(sample))
        return;
    const Platform::ThermalRecommendation recommendation = m_ThermalGovernor.Update(sample);
    rs.SetDynamicResolutionScaleCeiling(recommendation.RenderScaleCap);
}
#endif

void RuntimeHost::Shutdown()
{
    Settings::PlayerSettingsHost::SetTargets(EngineCore::GetInstance().GetPlayerSettings(), {});
    // Before InitRendering the device job is not joined yet; the context's Shutdown below joins it.
    if (Engine::Renderer::RenderDeviceContext* renderCtx = GetRenderDeviceContext())
    {
        if (auto* device = renderCtx->GetDevice())
            device->WaitForIdle();
    }
    // RenderGraph frame objects die BEFORE the device context: ~RGFrame drains its
    // own queue timelines, then the ring/pools free their physicals against
    // the still-live device. Reap the RenderServices stream slot first so no
    // dangling key survives in a still-alive RS.
    if (m_RenderGraphStream.Frame && m_RenderCtx)
    {
        if (auto* rs = m_RenderCtx->GetRenderServices())
            rs->Spine().RemovePipelineInstanceForFrame(m_RenderGraphStream.Frame.get());
        else if (auto* worldRenderer = m_RenderCtx->GetWorldRenderer())
            worldRenderer->OnFrameStreamRetired(*m_RenderGraphStream.Frame);
    }
    m_RenderGraphStream.Frame.reset();
    m_RenderGraphStream.UploadRing.reset();
    m_RenderGraphStream.TransientPool.reset();
    m_RenderGraphStream.PersistentPool.reset();

    auto* rs = m_RenderCtx ? m_RenderCtx->GetRenderServices() : nullptr;
    if (rs)
    {
        if (m_ViewId != 0)
        {
            rs->Views().ReleaseView(m_ViewId);
            m_ViewId = 0;
        }
        if (m_CameraId != 0)
        {
            rs->Views().ReleaseCamera(m_CameraId);
            m_CameraId = 0;
        }
    }
    else if (auto* worldRenderer = m_RenderCtx ? m_RenderCtx->GetWorldRenderer() : nullptr)
    {
        if (m_ViewId != 0)
        {
            worldRenderer->DestroyView(m_ViewId);
            m_ViewId = 0;
        }
    }

    // GameUIHost owns UIManager, whose element teardown can touch the asset
    // manager and rendering device. Destroy it before the render context and
    // EngineCore are torn down, rather than leaving it until the host's
    // destructor after those services are gone.
    m_UiPostProcessLifetime.reset();
    m_GameUI.reset();
    m_HostViews.reset();

    auto& engine = EngineCore::GetInstance();
    if (auto* world = engine.GetPrimaryWorld())
        ReleaseSceneRecipes(engine, *world);
    engine.DisableRenderingLoop();

    if (m_RenderCtx)
    {
        m_RenderCtx->Shutdown();
        m_RenderCtx.reset();
    }

    if (m_Window)
    {
        m_Window->Destroy();
        m_Window.reset();
    }

    Platform::Window::Terminate();

#if !defined(__EMSCRIPTEN__)
    m_NextThermalSampleAt = {};
    m_MainThreadQos.Release();
#endif
}

} // namespace GameEngine
