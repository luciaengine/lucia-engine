// The Player's run options: --headless, its fixed step, --quit-after, the benchmark paths and the audio
// output (--silent-audio over GE_AUDIO_OUTPUT). The refusals
// matter most: a headless server that silently ignored a bad frame count or a flag it
// cannot honor would run forever or produce nothing, with nobody watching a window.

#include "PlayerRunOptions.h"

#include <gtest/gtest.h>

#include <optional>
#include <utility>
#include <vector>

using GameEngine::ParsePlayerRunOptions;
using GameEngine::PlayerRunOptions;

namespace
{
namespace Audio = GameEngine::Audio;

std::optional<PlayerRunOptions> Parse(std::vector<const char*> args, const char* audioOutputEnvironment = nullptr)
{
    args.insert(args.begin(), "Player.exe");
    return ParsePlayerRunOptions(static_cast<int>(args.size()), args.data(), audioOutputEnvironment, std::filesystem::temp_directory_path());
}

Audio::AudioOutput OutputOf(std::vector<const char*> args, const char* audioOutputEnvironment)
{
    const std::optional<PlayerRunOptions> options = Parse(std::move(args), audioOutputEnvironment);
    EXPECT_TRUE(options);
    return options ? options->AudioOutput : Audio::AudioOutput::Device;
}
} // namespace

TEST(PlayerRunOptions, HeadlessStepsAtSixtyAndRunsUntilAskedToQuitByDefault)
{
    const std::optional<PlayerRunOptions> options = Parse({"--headless"});
    ASSERT_TRUE(options);
    EXPECT_TRUE(options->Headless);
    EXPECT_DOUBLE_EQ(options->HeadlessFps, 60.0);
    EXPECT_EQ(options->QuitAfterFrames, 0u);
}

TEST(PlayerRunOptions, HeadlessTakesTheFixedStepAndTheFrameCount)
{
    const std::optional<PlayerRunOptions> options = Parse({"--headless", "--fixed-fps", "30", "--quit-after", "600"});
    ASSERT_TRUE(options);
    EXPECT_DOUBLE_EQ(options->HeadlessFps, 30.0);
    EXPECT_EQ(options->QuitAfterFrames, 600u);
}

TEST(PlayerRunOptions, AQuitAfterThatIsNotAFrameCountIsRefusedInEveryRun)
{
    EXPECT_FALSE(Parse({"--quit-after", "abc"}));
    EXPECT_FALSE(Parse({"--quit-after", "-5"}));
    EXPECT_FALSE(Parse({"--headless", "--quit-after"}));
}

TEST(PlayerRunOptions, AHeadlessStepThatIsNotAPositiveRateIsRefused)
{
    EXPECT_FALSE(Parse({"--headless", "--fixed-fps", "0"}));
    EXPECT_FALSE(Parse({"--headless", "--fixed-fps", "fast"}));
    EXPECT_FALSE(Parse({"--headless", "--fixed-fps"}));
}

TEST(PlayerRunOptions, EveryFlagThatNeedsARenderDeviceIsRefusedUnderHeadless)
{
    for (auto args : {std::vector<const char*>{"--write-movie", "frame.mp4"}, {"--screenshot", "frame.png"},
                      {"--hdr"}, {"--hdr-mode", "auto"}, {"--hdr-bit-depth", "10"},
                      {"--hdr-swapchain-bit-depth", "10"}, {"--allow-hdr-toggle"}})
    {
        EXPECT_TRUE(Parse(args)) << args.front();
        args.push_back("--headless");
        EXPECT_FALSE(Parse(args)) << args.front();
    }
}

TEST(PlayerRunOptions, SilentAudioComesFromTheFlagOrTheEnvironmentAndTheFlagWins)
{
    EXPECT_EQ(OutputOf({}, nullptr), Audio::AudioOutput::Device);
    EXPECT_EQ(OutputOf({}, ""), Audio::AudioOutput::Device);
    EXPECT_EQ(OutputOf({"--silent-audio"}, nullptr), Audio::AudioOutput::Silent);
    EXPECT_EQ(OutputOf({}, "silent"), Audio::AudioOutput::Silent);
    EXPECT_EQ(OutputOf({}, " Silent\r"), Audio::AudioOutput::Silent);
    EXPECT_EQ(OutputOf({"--silent-audio"}, "device"), Audio::AudioOutput::Silent);
    EXPECT_EQ(OutputOf({"--headless", "--silent-audio"}, nullptr), Audio::AudioOutput::Silent);
}

TEST(PlayerRunOptions, AnUnrecognizedAudioOutputIsIgnoredAndTheDevicePlays)
{
    EXPECT_EQ(OutputOf({}, "mute"), Audio::AudioOutput::Device);
}

TEST(PlayerRunOptions, ABenchmarkTakesItsPlanAndItsResultPath)
{
    const std::optional<PlayerRunOptions> options =
        Parse({"--benchmark", "plan.json", "--benchmark-output", "result.json"});
    ASSERT_TRUE(options);
    EXPECT_EQ(options->BenchmarkPlanPath, std::filesystem::temp_directory_path() / "plan.json");
    EXPECT_EQ(options->BenchmarkOutputPath, std::filesystem::temp_directory_path() / "result.json");
    EXPECT_TRUE(Parse({})->BenchmarkPlanPath.empty());
}

TEST(PlayerRunOptions, ABenchmarkWithoutBothPathsOrWithAnotherRunLengthIsRefused)
{
    EXPECT_FALSE(Parse({"--benchmark", "plan.json"}));
    EXPECT_FALSE(Parse({"--benchmark-output", "result.json"}));
    EXPECT_FALSE(Parse({"--benchmark", "--benchmark-output", "result.json"}));
    EXPECT_FALSE(Parse({"--headless", "--benchmark", "plan.json", "--benchmark-output", "result.json"}));
    EXPECT_FALSE(Parse({"--quit-after", "60", "--benchmark", "plan.json", "--benchmark-output", "result.json"}));
}

TEST(PlayerRunOptions, FrameCountMustFitUint64AndContainOnlyDigits)
{
    for (const char* invalid : {"18446744073709551616", " -1", "+1"})
        EXPECT_FALSE(Parse({"--quit-after", invalid})) << invalid;
    const auto maximum = Parse({"--quit-after", "18446744073709551615"});
    ASSERT_TRUE(maximum);
    EXPECT_EQ(maximum->QuitAfterFrames, UINT64_MAX);
}

TEST(PlayerRunOptions, FixedRateMustProduceAPositiveFiniteSimulationStep)
{
    for (const char* rate : {"NaN", "inf", "1e999", "1e-310", "1e300"})
        EXPECT_FALSE(Parse({"--headless", "--fixed-fps", rate})) << rate;
    const auto fractional = Parse({"--headless", "--fixed-fps", "59.94"});
    ASSERT_TRUE(fractional);
    EXPECT_DOUBLE_EQ(fractional->HeadlessFps, 59.94);
}

TEST(PlayerRunOptions, FileOptionsRequireAPathBeforeTheNextFlag)
{
    for (const char* flag : {"--config", "--asset-root", "--screenshot", "--write-movie"})
    {
        EXPECT_FALSE(Parse({flag})) << flag;
        EXPECT_FALSE(Parse({flag, "--silent-audio"})) << flag;
        EXPECT_FALSE(Parse({flag, ""})) << flag;
    }
}

TEST(PlayerRunOptions, ScreenshotWarmupRequiresARepresentableWholeFrameCount)
{
    using GameEngine::PlayerScreenshotWarmupFrames;
    EXPECT_EQ(PlayerScreenshotWarmupFrames("23"), 23u);
    for (const char* invalid : {"0", "-1", "3oops", "4294967296"})
        EXPECT_EQ(PlayerScreenshotWarmupFrames(invalid), PlayerScreenshotWarmupFrames(nullptr)) << invalid;
}

TEST(PlayerRunOptions, ResolvesCaptureAndProjectPathsFromTheLaunchDirectory)
{
    const auto options = Parse({"--config", "my.config", "--asset-root", "Assets", "--screenshot", "-frame.png",
                                "--write-movie", "clip.mp4"});
    ASSERT_TRUE(options);
    const auto launch = std::filesystem::temp_directory_path();
    EXPECT_EQ(options->ScreenshotPath, launch / "-frame.png");
    EXPECT_EQ(options->MoviePath, launch / "clip.mp4");
    EXPECT_EQ(options->ConfigPath, launch / "my.config");
    EXPECT_EQ(options->AssetRoot, launch / "Assets");
}

TEST(PlayerRunOptions, BenchmarkOutputCannotOverwriteItsPlan)
{
    EXPECT_FALSE(Parse({"--benchmark", "tour.json", "--benchmark-output", "./tour.json"}));
}
