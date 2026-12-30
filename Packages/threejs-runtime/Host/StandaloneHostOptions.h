#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace GameEngine::ThreeJsRuntime
{

/// Renderer backend requested or selected for the standalone native Three.js host.
enum class HostRendererMode : uint8_t
{
    WebGpu = 0,
    PathTrace = 1
};

/// Benchmark and pacing mode for standalone host runs.
enum class HostBenchmarkMode : uint8_t
{
    None = 0,
    FrameWait = 1,
    WindowSwapchain = 2,
    Offscreen = 3
};

/// Result of resolving the requested renderer mode against runtime GPU capabilities.
struct HostRendererSelection
{
    HostRendererMode RequestedMode = HostRendererMode::WebGpu;
    HostRendererMode ActiveMode = HostRendererMode::WebGpu;
    bool UsedFallback = false;
    bool BackendAvailable = true;
    std::string Reason;
};

/// Parsed command-line options for the standalone native Three.js host.
struct StandaloneHostOptions
{
    static constexpr uint32_t kMinViewportDimension = 64u;
    static constexpr uint32_t kMaxViewportDimension = 16384u;
    static constexpr uint32_t kDefaultWidth = 1280u;
    static constexpr uint32_t kDefaultHeight = 720u;
    static constexpr std::string_view kDefaultTitle = "Lucia Three.js Host";

    std::filesystem::path EntryScript;
    std::filesystem::path ManifestPath;
    HostRendererMode Renderer = HostRendererMode::WebGpu;
    bool RendererSpecified = false;
    uint32_t Width = kDefaultWidth;
    uint32_t Height = kDefaultHeight;
    bool WidthSpecified = false;
    bool HeightSpecified = false;
    std::string Title = std::string(kDefaultTitle);
    bool TitleSpecified = false;
    bool ShowHud = false;
    bool Headless = false;
    HostBenchmarkMode BenchmarkMode = HostBenchmarkMode::None;
    std::filesystem::path CompatReportPath;
    bool SuspendWhenOccluded = true;
    double FrameBudgetMs = 0.0;
    bool DevWatch = false;
    uint64_t MaxFrames = 0;
    bool ShowHelp = false;
};

/// Parses a renderer mode string (`webgpu` or `pathtrace`, ASCII case-insensitive).
bool ParseHostRendererMode(std::string_view text, HostRendererMode& outMode);

/// Returns the canonical lowercase CLI/manifest name for a renderer mode.
std::string_view HostRendererModeToString(HostRendererMode mode);

/// Returns the human-readable label for a renderer mode.
std::string_view HostRendererModeDisplayName(HostRendererMode mode);

/// Parses standalone host CLI arguments (excluding argv[0]). Supports `--flag value` and `--flag=value`.
bool ParseStandaloneHostArgs(std::span<const std::string_view> args,
                             StandaloneHostOptions& outOptions,
                             std::string& outError);

/// Validates resolved host options prior to startup.
bool ValidateStandaloneHostOptions(const StandaloneHostOptions& options, std::string& outError);

/// Resolves the active renderer mode against available WebGPU and path-tracing capabilities.
HostRendererSelection SelectHostRendererMode(HostRendererMode requested,
                                             bool webGpuAvailable,
                                             bool pathTraceAvailable);

/// Returns the CLI usage summary printed for `--help` and invalid invocations.
std::string FormatStandaloneHostUsage();

} // namespace GameEngine::ThreeJsRuntime
