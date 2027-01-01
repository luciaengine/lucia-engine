#include "PlayerRunOptions.h"

#include "Engine/Build/GameConfig.h"
#include "Logger/Logger.h"

#include "Types/ParseNumber.h"
#include "Types/StringUtils.h"

#include <cctype>
#include <limits>
#include <string_view>

namespace GameEngine
{

GameConfig LoadPlayerGameConfig(const std::filesystem::path& staged, const std::filesystem::path& selected)
{
    GameConfig config = LoadGameConfig(selected);
    if (!config.playtestInspection || selected == staged)
        return config;

    // Only a missing directory entry identifies a template. A broken link is a staged configuration.
    std::error_code error;
    if (std::filesystem::symlink_status(staged, error).type() != std::filesystem::file_type::not_found)
        config.playtestInspection = !error && LoadGameConfig(staged).playtestInspection;
    return config;
}

namespace
{
bool HasFlag(int argc, const char* const* argv, std::string_view flag)
{
    for (int i = 1; i < argc; ++i)
    {
        if (argv[i] == flag)
            return true;
    }
    return false;
}

// The value after `flag`, or nullptr when the flag is absent; `present` says which.
const char* ValueAfter(int argc, const char* const* argv, std::string_view flag, bool& present)
{
    present = false;
    for (int i = 1; i < argc; ++i)
    {
        if (argv[i] != flag)
            continue;
        present = true;
        return i + 1 < argc ? argv[i + 1] : nullptr;
    }
    return nullptr;
}

// The path after a flag that reads or writes a file/directory into `path`; `path` stays empty when the flag is absent.
// A relative path is taken from `launchFolder` (the Player moves its working folder); an empty `launchFolder` leaves
// it as given. False, with the reason logged, when no path follows the flag.
bool ReadPath(int argc, const char* const* argv, std::string_view flag, const std::filesystem::path& launchFolder,
              std::filesystem::path& path)
{
    bool present = false;
    const char* value = ValueAfter(argc, argv, flag, present);
    if (!present)
        return true;
    if (!value || !*value || std::string_view(value).starts_with("--"))
    {
        Logger::Log::Error("Player: {} requires a file or directory path", flag);
        return false;
    }
    path = value;
    if (path.is_relative() && !launchFolder.empty())
        path = launchFolder / path;
    return true;
}

bool SameFile(const std::filesystem::path& first, const std::filesystem::path& second)
{
    std::error_code error;
    return !second.empty() && (first.lexically_normal() == second.lexically_normal()
        || std::filesystem::equivalent(first, second, error));
}

bool ValidatePlaytest(const PlayerRunOptions& options)
{
    if (options.PlaytestPath.empty() && options.PlaytestOutputPath.empty())
        return true;
    if (options.PlaytestPath.empty() || options.PlaytestOutputPath.empty()
        || SameFile(options.PlaytestPath, options.PlaytestOutputPath))
    {
        Logger::Log::Error("Player: provide --playtest <plan> and --playtest-output <new report> as separate paths.");
        return false;
    }
    if (!options.BenchmarkPlanPath.empty() || !options.MoviePath.empty() || options.QuitAfterFrames > 0)
    {
        Logger::Log::Error("Player: a playtest controls the run. Remove --benchmark, --write-movie and --quit-after.");
        return false;
    }
    for (const auto* other : {&options.ScreenshotPath, &options.TextureListPath, &options.FileOpenListPath})
    {
        if (SameFile(options.PlaytestPath, *other) || SameFile(options.PlaytestOutputPath, *other))
        {
            Logger::Log::Error("Player: use separate paths for the plan, report and other outputs.");
            return false;
        }
    }
    return true;
}

bool ValidateBenchmarkPaths(const PlayerRunOptions& options)
{
    if (options.BenchmarkPlanPath.empty() && options.BenchmarkOutputPath.empty())
        return true;
    if (options.BenchmarkPlanPath.empty() || options.BenchmarkOutputPath.empty())
    {
        Logger::Log::Error("Player: provide both --benchmark <plan> and --benchmark-output <result>");
        return false;
    }
    if (SameFile(options.BenchmarkPlanPath, options.BenchmarkOutputPath))
    {
        Logger::Log::Error("Player: --benchmark-output must name a different file from the benchmark plan");
        return false;
    }
    if (options.Headless)
    {
        Logger::Log::Error("Player: --benchmark measures rendered frames, so it cannot run with --headless. "
                           "Remove --headless.");
        return false;
    }
    if (options.QuitAfterFrames > 0)
    {
        Logger::Log::Error("Player: the benchmark plan sets the run's length, so --benchmark cannot run with "
                           "--quit-after. Remove --quit-after.");
        return false;
    }
    return true;
}

// A headless run has no render device, so these flags ask for output it cannot make.
constexpr const char* kDeviceOnlyFlags[] = {"--write-movie",       "--screenshot",    "--texture-list",
                                            "--hdr",               "--hdr-mode",      "--hdr-bit-depth",
                                            "--hdr-swapchain-bit-depth", "--allow-hdr-toggle", "--terrain-patch"};
} // namespace

uint32_t PlayerScreenshotWarmupFrames(const char* text)
{
    constexpr uint32_t kDefaultFrames = 12;
    uint64_t frames = 0;
    if (TryParsePlayerUint64(text, frames) && frames > 0 && frames <= std::numeric_limits<uint32_t>::max())
        return static_cast<uint32_t>(frames);
    return kDefaultFrames;
}

bool TryParsePlayerDouble(const char* text, double& out)
{
    if (!text)
        return false;
    const std::string_view token(text);
    return !token.empty() && !TrimWhitespaceView(token.substr(token.size() - 1)).empty() &&
           ParseStrictDecimal(token, out);
}

bool TryParsePlayerFrameRate(const char* text, double& out)
{
    double fps = 0.0;
    if (!TryParsePlayerDouble(text, fps) || fps <= 0.0)
        return false;
    const double step = 1.0 / fps;
    if (step > std::numeric_limits<float>::max() || static_cast<float>(step) == 0.0f)
        return false;
    out = fps;
    return true;
}

bool TryParsePlayerUint64(const char* text, uint64_t& out)
{
    const auto value = text ? ParseUnsigned(text) : std::nullopt;
    if (!value)
        return false;
    out = *value;
    return true;
}

std::optional<PlayerRunOptions> ParsePlayerRunOptions(int argc, const char* const* argv,
                                                      const std::filesystem::path& launchFolder)
{
    PlayerRunOptions options;
    options.Headless = HasFlag(argc, argv, "--headless");
    options.Unpaced = HasFlag(argc, argv, "--unpaced");
    // A windowed frame waits only for VSync or GE_FRAME_CAP, and a movie capture has no CPU frame wait.
    if (options.Unpaced && !options.Headless)
    {
        Logger::Log::Error("Player: --unpaced applies only to a headless run. Add --headless, or remove --unpaced.");
        return std::nullopt;
    }
    options.AudioOutput =
        HasFlag(argc, argv, "--silent-audio") ? Audio::AudioOutput::Silent : Audio::AudioOutput::Device;
    options.StartUnfocused = HasFlag(argc, argv, "--start-unfocused");

    bool present = false;
    const char* quitAfter = ValueAfter(argc, argv, "--quit-after", present);
    if (present && !TryParsePlayerUint64(quitAfter, options.QuitAfterFrames))
    {
        Logger::Log::Error("Player: --quit-after requires a non-negative frame count, for example --quit-after 600");
        return std::nullopt;
    }

    if (!ReadPath(argc, argv, "--config", launchFolder, options.ConfigPath) ||
        !ReadPath(argc, argv, "--terrain-patch", launchFolder, options.TerrainPatch) ||
        !ReadPath(argc, argv, "--asset-root", launchFolder, options.AssetRoot) ||
        !ReadPath(argc, argv, "--screenshot", launchFolder, options.ScreenshotPath) ||
        !ReadPath(argc, argv, "--write-movie", launchFolder, options.MoviePath) ||
        !ReadPath(argc, argv, "--texture-list", launchFolder, options.TextureListPath) ||
        !ReadPath(argc, argv, "--file-open-list", launchFolder, options.FileOpenListPath) ||
        !ReadPath(argc, argv, "--benchmark", launchFolder, options.BenchmarkPlanPath) ||
        !ReadPath(argc, argv, "--benchmark-output", launchFolder, options.BenchmarkOutputPath) ||
        !ReadPath(argc, argv, "--playtest", launchFolder, options.PlaytestPath) ||
        !ReadPath(argc, argv, "--playtest-output", launchFolder, options.PlaytestOutputPath) ||
        !ValidateBenchmarkPaths(options) || !ValidatePlaytest(options))
        return std::nullopt;

    const char* fixedFps = ValueAfter(argc, argv, "--fixed-fps", present);
    if (!options.Headless)
    {
        // Movie capture reads --fixed-fps as its frame rate; anything else has no fixed step.
        if (present && !HasFlag(argc, argv, "--write-movie"))
            Logger::Log::Warning("Player: --fixed-fps applies only with --headless or --write-movie; ignoring it");
        return options;
    }

    if (present && !TryParsePlayerFrameRate(fixedFps, options.HeadlessFps))
    {
        Logger::Log::Error("Player: --fixed-fps requires a positive numeric rate, for example --fixed-fps 60");
        return std::nullopt;
    }
    for (const char* flag : kDeviceOnlyFlags)
    {
        if (!HasFlag(argc, argv, flag))
            continue;
        Logger::Log::Error("Player: --headless runs without a render device, so {} cannot work. Remove {} "
                           "or run without --headless.",
                           flag, flag);
        return std::nullopt;
    }
    return options;
}

} // namespace GameEngine
