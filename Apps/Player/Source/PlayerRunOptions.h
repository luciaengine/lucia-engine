#pragma once

#include "Audio/AudioTypes.h"

#include <cstdint>
#include <filesystem>
#include <optional>

namespace GameEngine
{
struct GameConfig;

/// Loads the selected game.config. An alternate file can disable a staged build's inspection,
/// but it cannot enable inspection when the staged configuration has it off.
GameConfig LoadPlayerGameConfig(const std::filesystem::path& staged, const std::filesystem::path& selected);

/// How long and in what mode the Player runs, from the launch command.
struct PlayerRunOptions
{
    /// --headless: no window, render device, audio device or input device.
    bool Headless = false;
    /// --fixed-fps under --headless: the fixed step, in frames per second.
    double HeadlessFps = 60.0;
    /// --unpaced under --headless: the fixed steps run as fast as the machine allows, with no wait for
    /// wall-clock time.
    bool Unpaced = false;
    /// --quit-after: the run exits after this many frames; 0 runs until asked to quit.
    uint64_t QuitAfterFrames = 0;
    /// --silent-audio selects Silent; otherwise Device. AudioSystem::Initialize applies GE_AUDIO_OUTPUT.
    Audio::AudioOutput AudioOutput = Audio::AudioOutput::Device;
    /// --config: path to game.config; empty uses the staged configuration.
    std::filesystem::path ConfigPath;
    /// --asset-root: override for the asset root; empty uses the staged assets.
    std::filesystem::path AssetRoot;
    /// --terrain-patch: local editable terrain description, optional on desktop.
    std::filesystem::path TerrainPatch;
    /// --screenshot: the PNG of the first ready frame; empty when not asked for.
    std::filesystem::path ScreenshotPath;
    /// --write-movie: output video path; empty when not recording.
    std::filesystem::path MoviePath;
    /// --playtest and --playtest-output: a game encounter and its fresh result file.
    std::filesystem::path PlaytestPath;
    std::filesystem::path PlaytestOutputPath;
    /// --benchmark: the benchmark plan to run; empty for a normal run.
    std::filesystem::path BenchmarkPlanPath;
    /// --benchmark-output: where the benchmark run writes its result.
    std::filesystem::path BenchmarkOutputPath;
    /// --texture-list: the resident texture report; empty when not asked for.
    std::filesystem::path TextureListPath;
    /// --file-open-list: the list of the files the run opens through the engine's shared file reader; empty when
    /// not asked for.
    std::filesystem::path FileOpenListPath;
    /// --start-unfocused: the window shows without activation, so the program in use keeps the
    /// keyboard focus.
    bool StartUnfocused = false;
};

/// Relative file arguments resolve against `launchFolder`, the folder the command ran in.
/// Parses --headless, --fixed-fps, --unpaced, --quit-after, --silent-audio, --start-unfocused,
/// --config, --asset-root, --screenshot, --write-movie, --texture-list, --file-open-list,
/// --benchmark and --benchmark-output, --playtest and --playtest-output.
/// A playtest controls the run length. It accepts a final screenshot, or runs without a display
/// using only game input and world checks. It cannot run during a benchmark or movie capture.
/// Nullopt, with the reason and its fix logged, when the command line is refused: a --quit-after
/// that is not a non-negative frame count; an output/file flag with no path; --unpaced without
/// --headless; --benchmark without both paths, with --headless or with --quit-after (the plan sets
/// the run's length); or under --headless a --fixed-fps that is not a positive rate or a flag whose
/// output needs a render device (--write-movie, --screenshot, --texture-list and the HDR output
/// flags). HDR that game.config or the environment enables is not refused: it describes the display
/// a windowed run targets, and a headless run has none. A --fixed-fps outside --headless and movie
/// capture is logged as ignored.
///
/// --silent-audio sets AudioOutput to Silent; otherwise AudioOutput is Device.
/// AudioSystem::Initialize applies GE_AUDIO_OUTPUT when the audio system starts.
///
/// A relative --screenshot, --texture-list or --file-open-list path is taken from `launchFolder`, the folder
/// the command ran in, as --config is. An empty `launchFolder` (not known) leaves the path as given.
std::optional<PlayerRunOptions> ParsePlayerRunOptions(int argc, const char* const* argv,
                                                      const std::filesystem::path& launchFolder = {});

/// Positive GE_SCREENSHOT_WARMUP_FRAMES value, or the default capture warmup.
uint32_t PlayerScreenshotWarmupFrames(const char* text);

/// The whole of `text` as a finite decimal number; false for empty, partial or trailing text.
bool TryParsePlayerDouble(const char* text, double& out);
/// A positive FPS whose reciprocal is representable as a positive finite simulation step.
bool TryParsePlayerFrameRate(const char* text, double& out);
/// The whole of `text` as a non-negative integer; false for a sign, partial or trailing text.
bool TryParsePlayerUint64(const char* text, uint64_t& out);

} // namespace GameEngine
