#include "Core/ThreeJsSession.h"
#include "Host/StandaloneHostCompatibilityReport.h"
#include "Host/StandaloneHostDevWatcher.h"
#include "Host/StandaloneHostFrameBudget.h"
#include "Host/StandaloneHostHud.h"
#include "Host/StandaloneHostManifest.h"
#include "Host/StandaloneHostOptions.h"

#include "Core/ApplicationPaths.h"
#include "Core/EngineLoggerBridge.h"
#include "ECS/World.h"
#include "Logger/Logger.h"
#include "Platform/Window.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Types/PathUtils.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace
{

using GameEngine::ThreeJsRuntime::ApplyManifestDefaults;
using GameEngine::ThreeJsRuntime::ConvertRgba8ToBgra8;
using GameEngine::ThreeJsRuntime::FormatStandaloneHostUsage;
using GameEngine::ThreeJsRuntime::FrameBudgetConfig;
using GameEngine::ThreeJsRuntime::FrameBudgetDecision;
using GameEngine::ThreeJsRuntime::FrameTimingSample;
using GameEngine::ThreeJsRuntime::HostBenchmarkMode;
using GameEngine::ThreeJsRuntime::HostBenchmarkSample;
using GameEngine::ThreeJsRuntime::HostRendererMode;
using GameEngine::ThreeJsRuntime::HostRendererModeDisplayName;
using GameEngine::ThreeJsRuntime::HostRendererSelection;
using GameEngine::ThreeJsRuntime::LoadStandaloneHostManifest;
using GameEngine::ThreeJsRuntime::ParseStandaloneHostArgs;
using GameEngine::ThreeJsRuntime::SelectHostRendererMode;
using GameEngine::ThreeJsRuntime::StandaloneHostCompatibilityReport;
using GameEngine::ThreeJsRuntime::StandaloneHostDevWatcher;
using GameEngine::ThreeJsRuntime::StandaloneHostFrameBudget;
using GameEngine::ThreeJsRuntime::StandaloneHostHud;
using GameEngine::ThreeJsRuntime::StandaloneHostHudConfig;
using GameEngine::ThreeJsRuntime::StandaloneHostManifest;
using GameEngine::ThreeJsRuntime::StandaloneHostOptions;
using GameEngine::ThreeJsRuntime::ThreeJsSession;
using GameEngine::ThreeJsRuntime::ThreeJsSessionConfig;
using GameEngine::ThreeJsRuntime::ValidateStandaloneHostManifestFiles;
using GameEngine::ThreeJsRuntime::ValidateStandaloneHostOptions;
using GameEngine::ThreeJsRuntime::WebGLPathTracingSettings;

std::string_view BenchmarkModeName(HostBenchmarkMode mode)
{
    switch (mode)
    {
    case HostBenchmarkMode::FrameWait: return "bench";
    case HostBenchmarkMode::WindowSwapchain: return "window-bench";
    case HostBenchmarkMode::Offscreen: return "offscreen-bench";
    case HostBenchmarkMode::None: return "none";
    }
    return "none";
}

void EmitCompatibilityReport(const std::filesystem::path& path,
                             const StandaloneHostCompatibilityReport& report)
{
    if (path.empty())
        return;
    const std::string json = report.FormatJson();
    if (path == "-")
    {
        std::cout << json << "\n";
        return;
    }
    std::error_code ec;
    if (path.has_parent_path())
        std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (out.is_open())
        out << json << "\n";
    else
        Logger::Log::Warning("[ThreeJsStandaloneHost] Failed to write compatibility report to '{}'.",
                             GameEngine::PathToUtf8(path));
}

struct WindowFrameTimings
{
    double SubmitMs = 0.0;
    double PresentMs = 0.0;
    uint32_t AcquireAttempts = 1u;
};

constexpr uint64_t kHudLogIntervalFrames = 60u;

std::filesystem::path DiscoverOptionalDirectory(const std::vector<std::filesystem::path>& candidates,
                                                const std::filesystem::path& marker)
{
    std::error_code fsError;
    for (const std::filesystem::path& candidate : candidates)
    {
        if (candidate.empty() || !std::filesystem::is_directory(candidate, fsError) || fsError)
        {
            fsError.clear();
            continue;
        }
        if (marker.empty() || std::filesystem::exists(candidate / marker, fsError))
            return candidate.lexically_normal();
        fsError.clear();
    }
    return {};
}

std::filesystem::path ResolveExecutableDirectory(int argc, char** argv)
{
    const std::filesystem::path engineExeDir = GameEngine::ApplicationPaths::GetExecutableDirectory();
    if (!engineExeDir.empty())
        return engineExeDir;
    if (argc > 0 && argv[0] != nullptr)
    {
        std::error_code fsError;
        const std::filesystem::path canonicalExe =
            std::filesystem::weakly_canonical(GameEngine::PathFromUtf8(argv[0]), fsError);
        if (!fsError && canonicalExe.has_parent_path())
            return canonicalExe.parent_path();
    }
    return std::filesystem::current_path();
}

uint64_t ResolveGpuBudgetBytes(const GameEngine::Rendering::RenderingDeviceCapabilities& caps)
{
    if (caps.memoryTopology.has_value() && caps.memoryTopology->deviceLocalHeapBytesTotal > 0u)
        return caps.memoryTopology->deviceLocalHeapBytesTotal;
    return static_cast<uint64_t>(caps.dedicatedVideoMemory);
}

size_t AlignRowPitch(size_t value, size_t alignment)
{
    if (alignment <= 1u)
        return value;
    return ((value + alignment - 1u) / alignment) * alignment;
}

bool IsBgra8SwapchainFormat(GameEngine::Rendering::TextureFormat format)
{
    return format == GameEngine::Rendering::TextureFormat::BGRA8_UNORM ||
           format == GameEngine::Rendering::TextureFormat::BGRA8_SRGB;
}

struct SwapchainBlitCache
{
    GameEngine::Rendering::TextureHandle StagingTexture{};
    GameEngine::Rendering::TextureFormat StagingFormat = GameEngine::Rendering::TextureFormat::Unknown;
    GameEngine::Rendering::ResourceState StagingState = GameEngine::Rendering::ResourceState::Undefined;
    GameEngine::Rendering::BufferHandle ReadbackBuffer{};
    GameEngine::Rendering::BufferHandle UploadBuffer{};
    size_t BufferCapacityBytes = 0u;
    uint32_t Width = 0u;
    uint32_t Height = 0u;
    bool WarnedFormatMismatch = false;

    void Release(GameEngine::Rendering::IDevice& device)
    {
        if (StagingTexture.IsValid())
        {
            device.DestroyTexture(StagingTexture);
            StagingTexture = {};
        }
        if (ReadbackBuffer.IsValid())
        {
            device.DestroyBuffer(ReadbackBuffer);
            ReadbackBuffer = {};
        }
        if (UploadBuffer.IsValid())
        {
            device.DestroyBuffer(UploadBuffer);
            UploadBuffer = {};
        }
        BufferCapacityBytes = 0u;
        Width = 0u;
        Height = 0u;
        StagingFormat = GameEngine::Rendering::TextureFormat::Unknown;
        StagingState = GameEngine::Rendering::ResourceState::Undefined;
    }

    bool EnsureResources(GameEngine::Rendering::IDevice& device,
                         uint32_t width,
                         uint32_t height,
                         GameEngine::Rendering::TextureFormat format,
                         size_t rowPitchBytes)
    {
        const size_t requiredBytes = rowPitchBytes * static_cast<size_t>(height);
        if (StagingTexture.IsValid() && Width == width && Height == height && StagingFormat == format &&
            ReadbackBuffer.IsValid() && UploadBuffer.IsValid() && BufferCapacityBytes >= requiredBytes)
        {
            return true;
        }

        if (StagingTexture.IsValid())
        {
            device.DestroyTexture(StagingTexture);
            StagingTexture = {};
            StagingState = GameEngine::Rendering::ResourceState::Undefined;
        }
        GameEngine::Rendering::TextureDesc textureDesc{};
        textureDesc.width = width;
        textureDesc.height = height;
        textureDesc.format = static_cast<uint32_t>(format);
        textureDesc.usage = static_cast<uint32_t>(GameEngine::Rendering::TextureUsage::TransferSrc |
                                                  GameEngine::Rendering::TextureUsage::TransferDst);
        textureDesc.persistent = true;
        textureDesc.debugName = "ThreeJs.Bgra8SwapchainStage";
        StagingTexture = device.CreateTexture(textureDesc);
        StagingFormat = format;
        Width = width;
        Height = height;

        if (!ReadbackBuffer.IsValid() || !UploadBuffer.IsValid() || BufferCapacityBytes < requiredBytes)
        {
            if (ReadbackBuffer.IsValid())
                device.DestroyBuffer(ReadbackBuffer);
            if (UploadBuffer.IsValid())
                device.DestroyBuffer(UploadBuffer);
            ReadbackBuffer = device.CreateReadbackBuffer(requiredBytes, "ThreeJs.Bgra8Readback");
            UploadBuffer = device.CreateUploadBuffer(requiredBytes, "ThreeJs.Bgra8Upload");
            BufferCapacityBytes = (ReadbackBuffer.IsValid() && UploadBuffer.IsValid()) ? requiredBytes : 0u;
        }

        return StagingTexture.IsValid() && ReadbackBuffer.IsValid() && UploadBuffer.IsValid();
    }
};

bool RecordAndPresentWindowFrame(GameEngine::Rendering::IDevice& device,
                                  ThreeJsSession& session,
                                  SwapchainBlitCache& blitCache,
                                  WindowFrameTimings& outTimings,
                                  std::string& outError)
{
    outTimings = {};
    if (!device.BeginFrame())
    {
        outError = "IDevice::BeginFrame failed.";
        return false;
    }

    const GameEngine::Rendering::TextureHandle backbuffer = device.GetCurrentSwapchainImageHandle();
    auto commandList = device.CreateCommandList(GameEngine::Rendering::IDevice::QueueType::Graphics);
    if (!commandList)
    {
        device.Present();
        outError = "Failed to create graphics command list.";
        return false;
    }

    commandList->Begin();
    session.WebGLRenderer().RecordFrame(*commandList, GameEngine::Rendering::ResourceState::CopySource);

    const GameEngine::Rendering::TextureHandle outputTex = session.WebGLRenderer().OutputTexture();
    uint32_t swapchainWidth = 0;
    uint32_t swapchainHeight = 0;
    const bool hasSwapchainSize = device.GetSwapchainSize(swapchainWidth, swapchainHeight);
    const GameEngine::Rendering::TextureFormat swapchainFormat = device.GetSwapchainTextureFormat();
    const bool formatsMatch = swapchainFormat == GameEngine::Rendering::TextureFormat::RGBA8_UNORM;
    const bool isBgra8 = IsBgra8SwapchainFormat(swapchainFormat);
    const bool sizesMatch = hasSwapchainSize &&
                            swapchainWidth == session.WebGLRenderer().OutputWidth() &&
                            swapchainHeight == session.WebGLRenderer().OutputHeight();

    if (outputTex.IsValid() && backbuffer.IsValid() && sizesMatch && formatsMatch)
    {
        commandList->Barrier(GameEngine::Rendering::ResourceBarrier::CreateTextureBarrier(
            backbuffer, GameEngine::Rendering::ResourceState::Undefined,
            GameEngine::Rendering::ResourceState::CopyDest, 0u, 1u, 0u, 1u));
        commandList->CopyTexture(outputTex, backbuffer);
        commandList->Barrier(GameEngine::Rendering::ResourceBarrier::CreateTextureBarrier(
            backbuffer, GameEngine::Rendering::ResourceState::CopyDest,
            GameEngine::Rendering::ResourceState::Common, 0u, 1u, 0u, 1u));
    }
    else if (outputTex.IsValid() && backbuffer.IsValid() && sizesMatch && isBgra8)
    {
        const size_t rowAlignment = std::max<size_t>(1u, device.GetCapabilities().textureCopyRowPitchAlignment);
        const size_t rowPitchBytes = AlignRowPitch(static_cast<size_t>(swapchainWidth) * 4u, rowAlignment);
        const size_t totalBytes = rowPitchBytes * static_cast<size_t>(swapchainHeight);

        if (blitCache.EnsureResources(device, swapchainWidth, swapchainHeight, swapchainFormat, rowPitchBytes))
        {
            commandList->CopyTextureToBuffer(
                outputTex, blitCache.ReadbackBuffer, swapchainWidth, swapchainHeight, 0u, 0u, 0u, rowPitchBytes);
            commandList->End();
            const bool readbackSubmitted = device.QueueSubmit(
                GameEngine::Rendering::IDevice::QueueType::Graphics, {commandList.get()}, {}, {});
            if (!readbackSubmitted)
            {
                device.Present();
                outError = "IDevice::QueueSubmit failed for BGRA8 readback.";
                return false;
            }
            if (!device.WaitForSubmittedQueueWork(GameEngine::Rendering::IDevice::QueueType::Graphics))
                device.WaitForIdle();

            bool converted = false;
            void* readbackPtr = device.MapBuffer(blitCache.ReadbackBuffer);
            void* uploadPtr = device.MapBuffer(blitCache.UploadBuffer);
            if (readbackPtr != nullptr && uploadPtr != nullptr)
            {
                converted = ConvertRgba8ToBgra8(
                    static_cast<const uint8_t*>(readbackPtr),
                    static_cast<uint8_t*>(uploadPtr),
                    swapchainWidth,
                    swapchainHeight,
                    rowPitchBytes,
                    rowPitchBytes);
                if (converted)
                    device.FlushMappedRange(blitCache.UploadBuffer, 0u, totalBytes);
            }
            if (readbackPtr != nullptr)
                device.UnmapBuffer(blitCache.ReadbackBuffer);
            if (uploadPtr != nullptr)
                device.UnmapBuffer(blitCache.UploadBuffer);

            auto presentCmd = device.CreateCommandList(GameEngine::Rendering::IDevice::QueueType::Graphics);
            if (!presentCmd || !converted)
            {
                device.Present();
                outError = converted ? "Failed to create BGRA8 present command list."
                                     : "Failed to swizzle RGBA8 output into BGRA8 upload buffer.";
                return false;
            }

            presentCmd->Begin();
            presentCmd->CopyBufferToTextureSubresource(
                blitCache.UploadBuffer, blitCache.StagingTexture, 0u, 0u, swapchainWidth, swapchainHeight,
                0u, rowPitchBytes, 1u, totalBytes, 0u, 0u, blitCache.StagingState);
            presentCmd->Barrier(GameEngine::Rendering::ResourceBarrier::CreateTextureBarrier(
                blitCache.StagingTexture, GameEngine::Rendering::ResourceState::CopyDest,
                GameEngine::Rendering::ResourceState::CopySource, 0u, 1u, 0u, 1u));
            blitCache.StagingState = GameEngine::Rendering::ResourceState::CopySource;
            presentCmd->Barrier(GameEngine::Rendering::ResourceBarrier::CreateTextureBarrier(
                backbuffer, GameEngine::Rendering::ResourceState::Undefined,
                GameEngine::Rendering::ResourceState::CopyDest, 0u, 1u, 0u, 1u));
            presentCmd->CopyTexture(blitCache.StagingTexture, backbuffer);
            presentCmd->Barrier(GameEngine::Rendering::ResourceBarrier::CreateTextureBarrier(
                backbuffer, GameEngine::Rendering::ResourceState::CopyDest,
                GameEngine::Rendering::ResourceState::Common, 0u, 1u, 0u, 1u));
            presentCmd->End();

            const auto sub0 = std::chrono::steady_clock::now();
            const bool submitted = device.QueueSubmit(
                GameEngine::Rendering::IDevice::QueueType::Graphics, {presentCmd.get()}, {}, {});
            const auto pres0 = std::chrono::steady_clock::now();
            device.Present();
            const auto pres1 = std::chrono::steady_clock::now();
            outTimings.SubmitMs = std::chrono::duration<double, std::milli>(pres0 - sub0).count();
            outTimings.PresentMs = std::chrono::duration<double, std::milli>(pres1 - pres0).count();
            if (!submitted)
            {
                outError = "IDevice::QueueSubmit failed for BGRA8 present.";
                return false;
            }
            return true;
        }

        if (!blitCache.WarnedFormatMismatch)
        {
            blitCache.WarnedFormatMismatch = true;
            Logger::Log::Warning(
                "[ThreeJsStandaloneHost] Failed to allocate BGRA8 swapchain staging resources; frame copy skipped.");
        }
    }
    else if (outputTex.IsValid() && backbuffer.IsValid() && !formatsMatch && !isBgra8 &&
             !blitCache.WarnedFormatMismatch)
    {
        blitCache.WarnedFormatMismatch = true;
        Logger::Log::Warning(
            "[ThreeJsStandaloneHost] Unsupported swapchain format; frame copy skipped.");
    }

    commandList->End();
    const auto sub0 = std::chrono::steady_clock::now();
    const bool submitted = device.QueueSubmit(
        GameEngine::Rendering::IDevice::QueueType::Graphics, {commandList.get()}, {}, {});
    const auto pres0 = std::chrono::steady_clock::now();
    device.Present();
    const auto pres1 = std::chrono::steady_clock::now();
    outTimings.SubmitMs = std::chrono::duration<double, std::milli>(pres0 - sub0).count();
    outTimings.PresentMs = std::chrono::duration<double, std::milli>(pres1 - pres0).count();
    if (!submitted)
    {
        outError = "IDevice::QueueSubmit failed.";
        return false;
    }
    return true;
}

} // namespace

int main(int argc, char** argv)
{
    Logger::Log::RedirectToSharedState(GameEngine::GetEngineLoggerState());
    Logger::Log::Config logConfig{};
    logConfig.GlobalMinLevel = Logger::LogLevel::Info;
    Logger::Log::Initialize(logConfig);

    std::vector<std::string_view> cliArgs;
    cliArgs.reserve(argc > 1 ? static_cast<size_t>(argc - 1) : 0u);
    for (int argIndex = 1; argIndex < argc; ++argIndex)
        cliArgs.emplace_back(argv[argIndex]);

    StandaloneHostOptions options{};
    std::string error;
    if (!ParseStandaloneHostArgs(cliArgs, options, error))
    {
        Logger::Log::Error("[ThreeJsStandaloneHost] {}", error);
        std::cerr << error << "\n\n" << FormatStandaloneHostUsage();
        Logger::Log::Shutdown();
        return 1;
    }
    if (options.ShowHelp)
    {
        std::cout << FormatStandaloneHostUsage();
        Logger::Log::Shutdown();
        return 0;
    }

    const std::filesystem::path exeDir = ResolveExecutableDirectory(argc, argv);
    if (options.ManifestPath.empty() && options.EntryScript.empty())
    {
        std::error_code fsError;
        const std::filesystem::path bundledManifest = exeDir / "bundle" / "manifest.json";
        const std::filesystem::path adjacentManifest = exeDir / "manifest.json";
        if (std::filesystem::is_regular_file(bundledManifest, fsError) && !fsError)
            options.ManifestPath = bundledManifest;
        else if (std::filesystem::is_regular_file(adjacentManifest, fsError) && !fsError)
            options.ManifestPath = adjacentManifest;
    }

    StandaloneHostManifest manifest{};
    std::filesystem::path bundleRoot;
    if (!options.ManifestPath.empty())
    {
        if (!LoadStandaloneHostManifest(options.ManifestPath, manifest, error))
        {
            Logger::Log::Error("[ThreeJsStandaloneHost] {}", error);
            Logger::Log::Shutdown();
            return 1;
        }
        bundleRoot = options.ManifestPath.parent_path();
        if (bundleRoot.empty())
            bundleRoot = std::filesystem::current_path();
        if (!ValidateStandaloneHostManifestFiles(bundleRoot, manifest, error))
        {
            Logger::Log::Error("[ThreeJsStandaloneHost] {}", error);
            Logger::Log::Shutdown();
            return 1;
        }
        ApplyManifestDefaults(manifest, bundleRoot, options);
    }

    if (!ValidateStandaloneHostOptions(options, error))
    {
        Logger::Log::Error("[ThreeJsStandaloneHost] {}", error);
        std::cerr << error << "\n\n" << FormatStandaloneHostUsage();
        Logger::Log::Shutdown();
        return 1;
    }

    std::error_code fsError;
    if (!std::filesystem::is_regular_file(options.EntryScript, fsError) || fsError)
    {
        Logger::Log::Error("[ThreeJsStandaloneHost] Entry script not found: '{}'.",
                           GameEngine::PathToUtf8(options.EntryScript));
        Logger::Log::Shutdown();
        return 1;
    }

    const std::filesystem::path entryDir = options.EntryScript.parent_path();
    const std::filesystem::path projectRoot = bundleRoot.empty() ? entryDir : bundleRoot;
    const std::filesystem::path threeRoot = DiscoverOptionalDirectory(
        {entryDir / "node_modules" / "three", projectRoot / "node_modules" / "three"},
        std::filesystem::path("build") / "three.module.js");
    const std::filesystem::path webLibraryRoot = DiscoverOptionalDirectory(
        {entryDir / "node_modules" / "@lucia" / "web" / "dist" / "src",
         projectRoot / "node_modules" / "@lucia" / "web" / "dist" / "src"},
        "index.js");

    GameEngine::Platform::Window window;
    bool windowSystemInitialized = false;
    uint32_t viewportWidth = options.Width;
    uint32_t viewportHeight = options.Height;
    bool resizePending = false;
    uint32_t pendingWidth = viewportWidth;
    uint32_t pendingHeight = viewportHeight;

    if (!options.Headless)
    {
        if (!GameEngine::Platform::Window::Initialize())
        {
            Logger::Log::Error("[ThreeJsStandaloneHost] Failed to initialize windowing system.");
            Logger::Log::Shutdown();
            return 1;
        }
        windowSystemInitialized = true;

        GameEngine::Platform::WindowDesc windowDesc{};
        windowDesc.Title = options.Title;
        windowDesc.Width = static_cast<int>(options.Width);
        windowDesc.Height = static_cast<int>(options.Height);
        if (!window.Create(windowDesc))
        {
            Logger::Log::Error("[ThreeJsStandaloneHost] Failed to create host window.");
            GameEngine::Platform::Window::Terminate();
            Logger::Log::Shutdown();
            return 1;
        }

        window.SetFramebufferSizeHandler(
            [&resizePending, &pendingWidth, &pendingHeight](int width, int height) {
                if (width > 0 && height > 0)
                {
                    pendingWidth = static_cast<uint32_t>(width);
                    pendingHeight = static_cast<uint32_t>(height);
                    resizePending = true;
                }
            });

        int framebufferWidth = 0;
        int framebufferHeight = 0;
        window.GetFramebufferSize(framebufferWidth, framebufferHeight);
        if (framebufferWidth > 0 && framebufferHeight > 0)
        {
            viewportWidth = static_cast<uint32_t>(framebufferWidth);
            viewportHeight = static_cast<uint32_t>(framebufferHeight);
        }
    }

    GameEngine::Rendering::DeviceDesc deviceDesc{};
    deviceDesc.preferredAPI = GameEngine::Rendering::GraphicsAPI::Auto;
    deviceDesc.enableSwapchain = !options.Headless;
    deviceDesc.enableDynamicRendering = true;
    deviceDesc.applicationName = options.Title;
    std::unique_ptr<GameEngine::Rendering::IDevice> device = GameEngine::Rendering::DeviceFactory::CreateDevice(deviceDesc);
    if (!device || !device->Initialize(deviceDesc))
    {
        Logger::Log::Error("[ThreeJsStandaloneHost] Failed to initialize graphics device.");
        if (windowSystemInitialized)
        {
            window.Destroy();
            GameEngine::Platform::Window::Terminate();
        }
        Logger::Log::Shutdown();
        return 1;
    }

    if (!options.Headless &&
        !device->CreateAndActivateWindowTarget(window.GetNativeHandle(), viewportWidth, viewportHeight))
    {
        Logger::Log::Error("[ThreeJsStandaloneHost] Failed to create window swapchain target.");
        device->Shutdown();
        device.reset();
        window.Destroy();
        GameEngine::Platform::Window::Terminate();
        Logger::Log::Shutdown();
        return 1;
    }

    const GameEngine::Rendering::RenderingDeviceCapabilities& caps = device->GetCapabilities();
#if defined(GE_THREEJS_HAS_WGPU) && GE_THREEJS_HAS_WGPU
    const bool webGpuAvailable = true;
#else
    const bool webGpuAvailable = false;
#endif
    const bool pathTraceAvailable = caps.supportsRayQuery;
    const HostRendererSelection rendererSelection =
        SelectHostRendererMode(options.Renderer, webGpuAvailable, pathTraceAvailable);
    if (rendererSelection.UsedFallback)
        Logger::Log::Warning("[ThreeJsStandaloneHost] {}", rendererSelection.Reason);

    StandaloneHostCompatibilityReport compatReport{};
    compatReport.SetRendererSelection(rendererSelection);
    compatReport.SetDeviceInfo(
        device->GetAPI() == GameEngine::Rendering::GraphicsAPI::Metal ? "Metal"
            : (device->GetAPI() == GameEngine::Rendering::GraphicsAPI::Vulkan ? "Vulkan" : "Unknown"),
        device->GetHardwareDescription(),
        ResolveGpuBudgetBytes(caps),
        caps.supportsRayQuery);
    compatReport.RecordFeature("webgpu", options.Renderer == HostRendererMode::WebGpu, true, webGpuAvailable);
    compatReport.RecordFeature("ray_query", options.Renderer == HostRendererMode::PathTrace,
                               options.Renderer == HostRendererMode::PathTrace, caps.supportsRayQuery);
    if (rendererSelection.UsedFallback)
        compatReport.AddWarning(rendererSelection.Reason);

    Logger::Log::Info("[ThreeJsStandaloneHost] Starting '{}' with renderer '{}' ({}x{}, headless={}).",
                      GameEngine::PathToUtf8(options.EntryScript),
                      HostRendererModeDisplayName(rendererSelection.ActiveMode),
                      viewportWidth,
                      viewportHeight,
                      options.Headless);

    GameEngine::ECS::World world;
    ThreeJsSession session;
    ThreeJsSessionConfig sessionConfig{};
    sessionConfig.EntryScript = options.EntryScript;
    sessionConfig.ThreeRoot = threeRoot;
    sessionConfig.WebLibraryRoot = webLibraryRoot;
    sessionConfig.ProjectRoot = projectRoot;
    sessionConfig.ShaderCacheRoot = exeDir / ".Cache" / "ThreeJsShaderCache";
    sessionConfig.DeviceOverride = device.get();
    sessionConfig.AutoExecuteStandaloneWebGL = options.Headless;
    sessionConfig.StartPaused = false;
    sessionConfig.Viewport.Width = static_cast<int32_t>(viewportWidth);
    sessionConfig.Viewport.Height = static_cast<int32_t>(viewportHeight);

    int exitCode = 0;
    SwapchainBlitCache swapchainBlitCache{};
    if (!session.Start(sessionConfig, world, nullptr, nullptr, error))
    {
        Logger::Log::Error("[ThreeJsStandaloneHost] Failed to start session: {}", error);
        compatReport.AddError(error, true);
        exitCode = 1;
    }
    else
    {
        auto applyManifestPathTracing = [&]() {
            if (rendererSelection.ActiveMode == HostRendererMode::PathTrace || manifest.PathTracing.Enabled)
            {
                WebGLPathTracingSettings pathTraceSettings{};
                pathTraceSettings.Enabled = true;
                if (manifest.PathTracing.HasConfig)
                {
                    pathTraceSettings.MaxBounces = manifest.PathTracing.MaxBounces;
                    pathTraceSettings.SamplesPerPixel = manifest.PathTracing.SamplesPerPixel;
                    pathTraceSettings.Accumulate = manifest.PathTracing.Accumulate;
                    pathTraceSettings.Denoise = manifest.PathTracing.Denoise;
                    pathTraceSettings.DenoiseStrength = manifest.PathTracing.DenoiseStrength;
                    pathTraceSettings.DenoiseIterations = manifest.PathTracing.DenoiseIterations;
                    pathTraceSettings.SkyIntensity = manifest.PathTracing.SkyIntensity;
                    pathTraceSettings.RadianceClamp = manifest.PathTracing.RadianceClamp;
                    pathTraceSettings.Exposure = manifest.PathTracing.Exposure;
                }
                else
                {
                    pathTraceSettings.MaxBounces = 4u;
                    pathTraceSettings.SamplesPerPixel = 1u;
                    pathTraceSettings.Accumulate = true;
                    pathTraceSettings.Denoise = true;
                }
                session.WebGLRenderer().SetPathTracingSettings(pathTraceSettings);
            }
        };
        applyManifestPathTracing();

        StandaloneHostHudConfig hudConfig{};
        hudConfig.Enabled = options.ShowHud;
        StandaloneHostHud hud(hudConfig);
        hud.SetRendererInfo(rendererSelection.ActiveMode, device->GetHardwareDescription());

        FrameBudgetConfig budgetConfig{};
        budgetConfig.TargetBudgetMs = options.FrameBudgetMs > 0.0 ? options.FrameBudgetMs : 16.67;
        StandaloneHostFrameBudget frameBudget(budgetConfig);
        const bool enableFrameBudget = options.FrameBudgetMs > 0.0;

        StandaloneHostDevWatcher devWatcher(150u);
        if (options.DevWatch)
        {
            devWatcher.AddWatchRoot(options.EntryScript);
            if (!projectRoot.empty() && projectRoot != options.EntryScript)
                devWatcher.AddWatchRoot(projectRoot);
            devWatcher.RefreshBaseline();
            Logger::Log::Info("[ThreeJsStandaloneHost] Dev watcher active ({} files).",
                              devWatcher.TrackedFileCount());
        }

        const uint64_t gpuBudgetBytes = ResolveGpuBudgetBytes(caps);
        uint64_t frameIndex = 0;
        auto previousWall = std::chrono::steady_clock::now();
        const auto startWall = previousWall;

        while (options.MaxFrames == 0u || frameIndex < options.MaxFrames)
        {
            if (!options.Headless)
            {
                GameEngine::Platform::Window::PollEvents();
                if (window.ShouldClose())
                    break;
                if (options.SuspendWhenOccluded && options.BenchmarkMode != HostBenchmarkMode::Offscreen)
                {
                    int curFbW = 0;
                    int curFbH = 0;
                    window.GetFramebufferSize(curFbW, curFbH);
                    if (curFbW <= 0 || curFbH <= 0)
                    {
                        hud.RecordSuspendedFrame();
                        std::this_thread::sleep_for(std::chrono::milliseconds(16));
                        previousWall = std::chrono::steady_clock::now();
                        continue;
                    }
                }
                if (resizePending)
                {
                    resizePending = false;
                    viewportWidth = std::max(StandaloneHostOptions::kMinViewportDimension, pendingWidth);
                    viewportHeight = std::max(StandaloneHostOptions::kMinViewportDimension, pendingHeight);
                    device->RecreateActiveWindowTargetSwapchain(viewportWidth, viewportHeight);
                    session.Shims().ResizeViewport(
                        static_cast<int32_t>(viewportWidth), static_cast<int32_t>(viewportHeight), 1.0);
                    const uint32_t scaledW = std::max(
                        StandaloneHostOptions::kMinViewportDimension,
                        static_cast<uint32_t>(std::lround(viewportWidth * frameBudget.CurrentScale())));
                    const uint32_t scaledH = std::max(
                        StandaloneHostOptions::kMinViewportDimension,
                        static_cast<uint32_t>(std::lround(viewportHeight * frameBudget.CurrentScale())));
                    session.WebGLRenderer().SetOutputSize(enableFrameBudget ? scaledW : viewportWidth,
                                                          enableFrameBudget ? scaledH : viewportHeight);
                }
            }

            if (options.DevWatch)
            {
                const uint64_t nowMs = static_cast<uint64_t>(
                    std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - startWall)
                        .count());
                std::vector<std::filesystem::path> changedFiles;
                if (devWatcher.Poll(nowMs, changedFiles))
                {
                    Logger::Log::Info("[ThreeJsStandaloneHost] Reloading after {} changed file(s).",
                                      changedFiles.size());
                    device->WaitForIdle();
                    session.Stop();
                    if (!session.Start(sessionConfig, world, nullptr, nullptr, error))
                    {
                        Logger::Log::Error("[ThreeJsStandaloneHost] Hot reload failed: {}", error);
                        compatReport.AddError(error, true);
                        exitCode = 1;
                        break;
                    }
                    applyManifestPathTracing();
                    frameBudget.Reset();
                }
            }

            const auto frameStart = std::chrono::steady_clock::now();
            const float deltaSeconds = std::clamp(
                std::chrono::duration<float>(frameStart - previousWall).count(), 0.0f, 0.25f);
            previousWall = frameStart;

            if (!session.Tick(deltaSeconds, error))
            {
                Logger::Log::Error("[ThreeJsStandaloneHost] Session tick failed: {}", error);
                compatReport.AddError(error, true);
                exitCode = 1;
                break;
            }

            WindowFrameTimings winTimings{};
            if (!options.Headless &&
                !RecordAndPresentWindowFrame(*device, session, swapchainBlitCache, winTimings, error))
            {
                Logger::Log::Error("[ThreeJsStandaloneHost] Present failed: {}", error);
                compatReport.AddError(error, true);
                exitCode = 1;
                break;
            }

            double gpuWaitMs = 0.0;
            if (options.BenchmarkMode == HostBenchmarkMode::FrameWait)
            {
                const auto wait0 = std::chrono::steady_clock::now();
                device->WaitForIdle();
                gpuWaitMs = std::chrono::duration<double, std::milli>(
                                std::chrono::steady_clock::now() - wait0)
                                .count();
            }

            ++frameIndex;
            const double frameMs =
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - frameStart).count();
            hud.RecordFrame(frameMs, 0u, static_cast<uint64_t>(device->DebugGetAllocatedBytes()), gpuBudgetBytes);
            if (options.BenchmarkMode != HostBenchmarkMode::None)
            {
                hud.RecordBenchmarkSample(HostBenchmarkSample{
                    .FrameMs = frameMs,
                    .SubmitMs = winTimings.SubmitMs,
                    .PresentMs = winTimings.PresentMs,
                    .GpuWaitMs = gpuWaitMs,
                    .AcquireAttempts = winTimings.AcquireAttempts,
                });
            }

            if (enableFrameBudget)
            {
                const FrameBudgetDecision decision = frameBudget.Update(FrameTimingSample{
                    .CpuMs = frameMs,
                    .GpuMs = gpuWaitMs,
                    .PresentMs = winTimings.PresentMs,
                });
                if (decision.ScaleChanged)
                {
                    const uint32_t scaledW = std::max(
                        StandaloneHostOptions::kMinViewportDimension,
                        static_cast<uint32_t>(std::lround(viewportWidth * decision.RenderScale)));
                    const uint32_t scaledH = std::max(
                        StandaloneHostOptions::kMinViewportDimension,
                        static_cast<uint32_t>(std::lround(viewportHeight * decision.RenderScale)));
                    session.WebGLRenderer().SetOutputSize(scaledW, scaledH);
                }
            }

            if (hud.IsEnabled() &&
                (frameIndex % kHudLogIntervalFrames == 0u ||
                 (options.MaxFrames > 0u && frameIndex == options.MaxFrames)))
            {
                const std::string overlayText = hud.FormatOverlayText();
                Logger::Log::Info("[ThreeJsStandaloneHost] {}", overlayText);
                if (!options.Headless)
                    window.SetTitle(options.Title + " — " + overlayText);
            }
        }

        const auto pipelineTel = session.WebGpuBridge().GetPipelineTelemetry();
        compatReport.SetStartupPipelineMs(pipelineTel.FirstPipelinesMs, pipelineTel.CacheHits);
        if (options.BenchmarkMode != HostBenchmarkMode::None)
            std::cout << hud.FormatBenchmarkSummaryJson(BenchmarkModeName(options.BenchmarkMode)) << "\n";
    }

    EmitCompatibilityReport(options.CompatReportPath, compatReport);

    session.Stop();
    device->WaitForIdle();
    swapchainBlitCache.Release(*device);
    device->Shutdown();
    device.reset();

    if (windowSystemInitialized)
    {
        window.Destroy();
        GameEngine::Platform::Window::Terminate();
    }
    Logger::Log::Shutdown();
    return exitCode;
}
