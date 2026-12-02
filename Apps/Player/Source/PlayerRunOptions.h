#pragma once

#include "Audio/AudioTypes.h"

#include <cstdint>
#include <filesystem>
#include <optional>

namespace GameEngine
{

/// How long and in what mode the Player runs, from the launch command.
struct PlayerRunOptions
{
    /// --headless: no window, render device, audio device or input device.
    bool Headless = false;
    /// --fixed-fps under --headless: the fixed step, in frames per second.
    double HeadlessFps = 60.0;
    /// --quit-after: the run exits after this many frames; 0 runs until asked to quit.
    uint64_t QuitAfterFrames = 0;
    /// --silent-audio, else GE_AUDIO_OUTPUT: where the game's audio goes.
    Audio::AudioOutput AudioOutput = Audio::AudioOutput::Device;
    std::filesystem::path ConfigPath;
    std::filesystem::path AssetRoot;
    std::filesystem::path ScreenshotPath;
    std::filesystem::path MoviePath;
    /// --benchmark: the benchmark plan to run; empty for a normal run.
    std::filesystem::path BenchmarkPlanPath;
    /// --benchmark-output: where the benchmark run writes its result.
    std::filesystem::path BenchmarkOutputPath;
};

/// Relative file arguments resolve against the launch directory.
/// Parses --headless, --fixed-fps, --quit-after, --silent-audio, --benchmark and --benchmark-output.
/// Nullopt, with the reason and its fix logged, when the command line is refused: a --quit-after
/// that is not a non-negative frame count; --benchmark without both paths, with --headless or with
/// --quit-after (the plan sets the run's length); or under --headless a --fixed-fps that is not a positive
/// rate or a flag whose output needs a render device (--write-movie, --screenshot and
/// the HDR output flags). HDR that game.config or the environment enables is not
/// refused: it describes the display a windowed run targets, and a headless run has
/// none. A --fixed-fps outside --headless and movie capture is logged as ignored.
///
/// `audioOutputEnvironment` is the raw value of GE_AUDIO_OUTPUT (null or empty when
/// unset); --silent-audio wins over it. A value that is neither "silent" nor "device"
/// is logged and ignored, leaving the device output.
std::optional<PlayerRunOptions> ParsePlayerRunOptions(int argc, const char* const* argv,
                                                      const char* audioOutputEnvironment,
                                                      const std::filesystem::path& launchDirectory);

/// Positive GE_SCREENSHOT_WARMUP_FRAMES value, or the default capture warmup.
uint32_t PlayerScreenshotWarmupFrames(const char* text);

/// The whole of `text` as a finite decimal number; false for empty, partial or trailing text.
bool TryParsePlayerDouble(const char* text, double& out);
/// A positive FPS whose reciprocal is representable as a positive finite simulation step.
bool TryParsePlayerFrameRate(const char* text, double& out);
/// The whole of `text` as a non-negative integer; false for a sign, partial or trailing text.
bool TryParsePlayerUint64(const char* text, uint64_t& out);

} // namespace GameEngine
