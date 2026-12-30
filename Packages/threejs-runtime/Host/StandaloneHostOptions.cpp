#include "StandaloneHostOptions.h"

#include "Types/ParseNumber.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"

#include <cmath>
#include <optional>
#include <utility>

namespace GameEngine::ThreeJsRuntime
{
namespace
{

bool ConsumeFlagValue(std::span<const std::string_view> args,
                      size_t& argIndex,
                      bool hasInlineValue,
                      std::string_view inlineValue,
                      std::string_view flagName,
                      std::string_view& outValue,
                      std::string& outError)
{
    if (hasInlineValue)
    {
        outValue = inlineValue;
        return true;
    }
    if (argIndex + 1 >= args.size())
    {
        outError = "Missing value for option " + std::string(flagName) + ".";
        return false;
    }
    ++argIndex;
    outValue = args[argIndex];
    return true;
}

bool ParseDimension(std::string_view text, std::string_view flagName, uint32_t& outValue, std::string& outError)
{
    const std::optional<uint64_t> parsed = ParseUnsigned(text);
    if (!parsed.has_value() ||
        *parsed < StandaloneHostOptions::kMinViewportDimension ||
        *parsed > StandaloneHostOptions::kMaxViewportDimension)
    {
        outError = "Invalid value '" + std::string(text) + "' for " + std::string(flagName) +
                   " (expected integer in range [" +
                   std::to_string(StandaloneHostOptions::kMinViewportDimension) + ", " +
                   std::to_string(StandaloneHostOptions::kMaxViewportDimension) + "]).";
        return false;
    }
    outValue = static_cast<uint32_t>(*parsed);
    return true;
}

} // namespace

bool ParseHostRendererMode(std::string_view text, HostRendererMode& outMode)
{
    const std::string_view trimmed = TrimWhitespaceView(text);
    if (EqualsIgnoreCase(trimmed, "webgpu"))
    {
        outMode = HostRendererMode::WebGpu;
        return true;
    }
    if (EqualsIgnoreCase(trimmed, "pathtrace"))
    {
        outMode = HostRendererMode::PathTrace;
        return true;
    }
    return false;
}

std::string_view HostRendererModeToString(HostRendererMode mode)
{
    switch (mode)
    {
    case HostRendererMode::WebGpu: return "webgpu";
    case HostRendererMode::PathTrace: return "pathtrace";
    }
    return "webgpu";
}

std::string_view HostRendererModeDisplayName(HostRendererMode mode)
{
    switch (mode)
    {
    case HostRendererMode::WebGpu: return "WebGPU";
    case HostRendererMode::PathTrace: return "Path Trace";
    }
    return "WebGPU";
}

bool ParseStandaloneHostArgs(std::span<const std::string_view> args,
                             StandaloneHostOptions& outOptions,
                             std::string& outError)
{
    StandaloneHostOptions parsed{};
    outError.clear();

    for (size_t argIndex = 0; argIndex < args.size(); ++argIndex)
    {
        const std::string_view token = args[argIndex];
        if (token == "-h" || token == "--help")
        {
            parsed.ShowHelp = true;
            continue;
        }
        if (token == "--hud")
        {
            parsed.ShowHud = true;
            continue;
        }
        if (token == "--headless")
        {
            parsed.Headless = true;
            continue;
        }
        if (token == "--bench")
        {
            if (parsed.BenchmarkMode != HostBenchmarkMode::None)
            {
                outError = "Only one of --bench, --window-bench, or --offscreen-bench may be specified.";
                return false;
            }
            parsed.BenchmarkMode = HostBenchmarkMode::FrameWait;
            continue;
        }
        if (token == "--window-bench")
        {
            if (parsed.BenchmarkMode != HostBenchmarkMode::None)
            {
                outError = "Only one of --bench, --window-bench, or --offscreen-bench may be specified.";
                return false;
            }
            parsed.BenchmarkMode = HostBenchmarkMode::WindowSwapchain;
            continue;
        }
        if (token == "--offscreen-bench")
        {
            if (parsed.BenchmarkMode != HostBenchmarkMode::None)
            {
                outError = "Only one of --bench, --window-bench, or --offscreen-bench may be specified.";
                return false;
            }
            parsed.BenchmarkMode = HostBenchmarkMode::Offscreen;
            parsed.Headless = true;
            continue;
        }
        if (token == "--suspend-when-occluded")
        {
            parsed.SuspendWhenOccluded = true;
            continue;
        }
        if (token == "--no-suspend-when-occluded")
        {
            parsed.SuspendWhenOccluded = false;
            continue;
        }
        if (token == "--dev-watch")
        {
            parsed.DevWatch = true;
            continue;
        }

        const size_t equalsPos = token.find('=');
        const bool hasInlineValue = equalsPos != std::string_view::npos;
        const std::string_view flag = hasInlineValue ? token.substr(0, equalsPos) : token;
        const std::string_view inlineValue = hasInlineValue ? token.substr(equalsPos + 1) : std::string_view{};

        if (flag == "--entry")
        {
            std::string_view value;
            if (!ConsumeFlagValue(args, argIndex, hasInlineValue, inlineValue, flag, value, outError))
                return false;
            if (value.empty())
            {
                outError = "Option --entry requires a non-empty script path.";
                return false;
            }
            const std::optional<std::filesystem::path> entryPath = PathFromUtf8IfValid(value);
            if (!entryPath.has_value())
            {
                outError = "Option --entry must be valid UTF-8.";
                return false;
            }
            parsed.EntryScript = *entryPath;
            continue;
        }

        if (flag == "--manifest")
        {
            std::string_view value;
            if (!ConsumeFlagValue(args, argIndex, hasInlineValue, inlineValue, flag, value, outError))
                return false;
            if (value.empty())
            {
                outError = "Option --manifest requires a non-empty file path.";
                return false;
            }
            const std::optional<std::filesystem::path> manifestPath = PathFromUtf8IfValid(value);
            if (!manifestPath.has_value())
            {
                outError = "Option --manifest must be valid UTF-8.";
                return false;
            }
            parsed.ManifestPath = *manifestPath;
            continue;
        }

        if (flag == "--renderer")
        {
            std::string_view value;
            if (!ConsumeFlagValue(args, argIndex, hasInlineValue, inlineValue, flag, value, outError))
                return false;
            if (!ParseHostRendererMode(value, parsed.Renderer))
            {
                outError = "Invalid renderer mode '" + std::string(value) +
                           "'. Expected 'webgpu' or 'pathtrace'.";
                return false;
            }
            parsed.RendererSpecified = true;
            continue;
        }

        if (flag == "--width")
        {
            std::string_view value;
            if (!ConsumeFlagValue(args, argIndex, hasInlineValue, inlineValue, flag, value, outError))
                return false;
            if (!ParseDimension(value, flag, parsed.Width, outError))
                return false;
            parsed.WidthSpecified = true;
            continue;
        }

        if (flag == "--height")
        {
            std::string_view value;
            if (!ConsumeFlagValue(args, argIndex, hasInlineValue, inlineValue, flag, value, outError))
                return false;
            if (!ParseDimension(value, flag, parsed.Height, outError))
                return false;
            parsed.HeightSpecified = true;
            continue;
        }

        if (flag == "--title")
        {
            std::string_view value;
            if (!ConsumeFlagValue(args, argIndex, hasInlineValue, inlineValue, flag, value, outError))
                return false;
            if (value.empty())
            {
                outError = "Option --title requires a non-empty window title.";
                return false;
            }
            parsed.Title.assign(value);
            parsed.TitleSpecified = true;
            continue;
        }

        if (flag == "--compat-report")
        {
            std::string_view value;
            if (!ConsumeFlagValue(args, argIndex, hasInlineValue, inlineValue, flag, value, outError))
                return false;
            if (value.empty())
            {
                outError = "Option --compat-report requires a non-empty path (or '-' for stdout).";
                return false;
            }
            const std::optional<std::filesystem::path> reportPath = PathFromUtf8IfValid(value);
            if (!reportPath.has_value())
            {
                outError = "Option --compat-report must be valid UTF-8.";
                return false;
            }
            parsed.CompatReportPath = *reportPath;
            continue;
        }

        if (flag == "--frame-budget-ms")
        {
            std::string_view value;
            if (!ConsumeFlagValue(args, argIndex, hasInlineValue, inlineValue, flag, value, outError))
                return false;
            const std::optional<double> parsedMs = ParseDouble(value);
            if (!parsedMs.has_value() || !std::isfinite(*parsedMs) || *parsedMs < 1.0 || *parsedMs > 250.0)
            {
                outError = "Invalid value '" + std::string(value) +
                           "' for --frame-budget-ms (expected finite number in range [1, 250]).";
                return false;
            }
            parsed.FrameBudgetMs = *parsedMs;
            continue;
        }

        if (flag == "--frames")
        {
            std::string_view value;
            if (!ConsumeFlagValue(args, argIndex, hasInlineValue, inlineValue, flag, value, outError))
                return false;
            const std::optional<uint64_t> frameLimit = ParseUnsigned(value);
            if (!frameLimit.has_value())
            {
                outError = "Invalid value '" + std::string(value) +
                           "' for --frames (expected non-negative integer).";
                return false;
            }
            parsed.MaxFrames = *frameLimit;
            continue;
        }

        outError = "Unknown option '" + std::string(token) + "'.";
        return false;
    }

    outOptions = std::move(parsed);
    return true;
}

bool ValidateStandaloneHostOptions(const StandaloneHostOptions& options, std::string& outError)
{
    outError.clear();
    if (options.ShowHelp)
        return true;

    if (options.EntryScript.empty())
    {
        outError = "Missing entry script. Pass --entry <bundle.js> or --manifest <path>.";
        return false;
    }
    if (options.Width < StandaloneHostOptions::kMinViewportDimension ||
        options.Width > StandaloneHostOptions::kMaxViewportDimension)
    {
        outError = "Viewport width is out of supported range.";
        return false;
    }
    if (options.Height < StandaloneHostOptions::kMinViewportDimension ||
        options.Height > StandaloneHostOptions::kMaxViewportDimension)
    {
        outError = "Viewport height is out of supported range.";
        return false;
    }
    if (options.FrameBudgetMs != 0.0 &&
        (!std::isfinite(options.FrameBudgetMs) || options.FrameBudgetMs < 1.0 || options.FrameBudgetMs > 250.0))
    {
        outError = "Frame budget must be in range [1, 250] ms.";
        return false;
    }
    if (options.Title.empty())
    {
        outError = "Window title must not be empty.";
        return false;
    }
    return true;
}

HostRendererSelection SelectHostRendererMode(HostRendererMode requested,
                                             bool webGpuAvailable,
                                             bool pathTraceAvailable)
{
    HostRendererSelection selection{};
    selection.RequestedMode = requested;

    if (requested == HostRendererMode::PathTrace)
    {
        if (pathTraceAvailable)
        {
            selection.ActiveMode = HostRendererMode::PathTrace;
            return selection;
        }
        if (webGpuAvailable)
        {
            selection.ActiveMode = HostRendererMode::WebGpu;
            selection.UsedFallback = true;
            selection.Reason = "Hardware path tracing is unavailable; falling back to WebGPU.";
            return selection;
        }
        selection.ActiveMode = HostRendererMode::WebGpu;
        selection.UsedFallback = true;
        selection.BackendAvailable = false;
        selection.Reason = "Neither hardware path tracing nor WebGPU is available on this host.";
        return selection;
    }

    if (webGpuAvailable)
    {
        selection.ActiveMode = HostRendererMode::WebGpu;
        return selection;
    }
    if (pathTraceAvailable)
    {
        selection.ActiveMode = HostRendererMode::PathTrace;
        selection.UsedFallback = true;
        selection.Reason = "WebGPU is unavailable; falling back to hardware path tracing.";
        return selection;
    }
    selection.ActiveMode = HostRendererMode::WebGpu;
    selection.UsedFallback = true;
    selection.BackendAvailable = false;
    selection.Reason = "Neither WebGPU nor hardware path tracing is available on this host.";
    return selection;
}

std::string FormatStandaloneHostUsage()
{
    return "Usage: ThreeJsStandaloneHost [options]\n"
           "  --entry <bundle.js>          Entry JavaScript module to execute.\n"
           "  --manifest <path>            Bundle manifest JSON (defaults to ./bundle/manifest.json).\n"
           "  --renderer <webgpu|pathtrace> Preferred renderer backend (default: webgpu).\n"
           "  --width <pixels>             Viewport width (64..16384, default: 1280).\n"
           "  --height <pixels>            Viewport height (64..16384, default: 720).\n"
           "  --title <text>               Window title (default: Lucia Three.js Host).\n"
           "  --hud                        Enable lightweight performance HUD readouts.\n"
           "  --headless                   Run without creating an OS window or swapchain.\n"
           "  --bench                      Benchmark per-frame GPU wait latency and print JSON summary.\n"
           "  --window-bench               Benchmark swapchain acquire/submit/present latency.\n"
           "  --offscreen-bench            Benchmark uncapped offscreen throughput (implies --headless).\n"
           "  --compat-report <path|->     Write privacy-scrubbed compatibility report JSON.\n"
           "  --suspend-when-occluded      Suspend rendering while the window is minimized (default).\n"
           "  --no-suspend-when-occluded   Keep rendering while minimized.\n"
           "  --frame-budget-ms <ms>       Enable adaptive render-scale governor (1..250 ms).\n"
           "  --dev-watch                  Watch watched script files and hot-reload on save.\n"
           "  --frames <N>                 Exit cleanly after N frames (0 runs until closed).\n"
           "  -h, --help                   Show this help text.\n";
}

} // namespace GameEngine::ThreeJsRuntime
