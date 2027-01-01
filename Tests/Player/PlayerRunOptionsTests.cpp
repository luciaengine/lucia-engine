// The Player run options: --headless with its fixed step and --unpaced, --quit-after, the benchmark paths,
// the audio output (--silent-audio over GE_AUDIO_OUTPUT), the output paths and --start-unfocused. The refusals
// matter most: a headless run that ignores a bad value or a flag it cannot honor runs forever or writes nothing,
// and no person watches a window.

#include "PlayerRunOptions.h"

#include "EngineLogCapture.h"
#include "Logger/Logger.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using GameEngine::ParsePlayerRunOptions;
using GameEngine::PlayerRunOptions;

namespace
{
namespace Audio = GameEngine::Audio;

std::optional<PlayerRunOptions> Parse(std::vector<const char*> args,
                                      const std::filesystem::path& launchFolder = {})
{
    args.insert(args.begin(), "Player.exe");
    return ParsePlayerRunOptions(static_cast<int>(args.size()), args.data(), launchFolder);
}

Audio::AudioOutput OutputOf(std::vector<const char*> args)
{
    const std::optional<PlayerRunOptions> options = Parse(std::move(args));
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

TEST(PlayerRunOptions, UnpacedOnlyWithHeadless)
{
    const std::optional<PlayerRunOptions> paced = Parse({"--headless"});
    ASSERT_TRUE(paced);
    EXPECT_FALSE(paced->Unpaced) << "without the flag a headless run is paced";

    const std::optional<PlayerRunOptions> unpaced = Parse({"--headless", "--unpaced", "--fixed-fps", "30"});
    ASSERT_TRUE(unpaced);
    EXPECT_TRUE(unpaced->Unpaced);
    EXPECT_DOUBLE_EQ(unpaced->HeadlessFps, 30.0) << "--unpaced keeps the fixed step";

    std::vector<std::string> captured;
    {
        GameEngine::TestLog::ScopedEngineLogCapture capture(&captured);
        EXPECT_FALSE(Parse({"--unpaced"})) << "a windowed run has no headless wait to remove";
        Logger::Log::Flush();
    }
    EXPECT_EQ(GameEngine::TestLog::CountLinesContaining(
                  captured, "Player: --unpaced applies only to a headless run. Add --headless, or remove --unpaced."),
              1u)
        << "the refusal names its fix";
    EXPECT_FALSE(Parse({"--unpaced", "--write-movie", "out.mp4"})) << "a movie capture has no CPU frame wait";
}

TEST(PlayerRunOptions, APlaytestOwnsTheRunAndRequiresSeparateInputAndOutput)
{
    EXPECT_TRUE(Parse({"--playtest", "route.json", "--playtest-output", "report.json", "--screenshot", "end.png"}));
    EXPECT_TRUE(Parse({"--headless", "--unpaced", "--playtest", "route.json", "--playtest-output", "out.json"}));
    EXPECT_FALSE(Parse({"--playtest", "route.json"}));
    EXPECT_FALSE(Parse({"--playtest-output", "report.json"}));
    EXPECT_FALSE(Parse({"--playtest", "route.json", "--playtest-output", "./route.json"}));
    EXPECT_FALSE(Parse({"--playtest", "route.json", "--playtest-output", "report.json", "--quit-after", "5"}));
    EXPECT_FALSE(Parse({"--playtest", "route.json", "--playtest-output", "report.json", "--write-movie", "a.mp4"}));
    EXPECT_FALSE(Parse({"--playtest", "route.json", "--playtest-output", "report.json", "--screenshot", "route.json"}));
    EXPECT_FALSE(Parse({"--playtest", "route.json", "--playtest-output", "report.json", "--benchmark", "b.json",
                        "--benchmark-output", "o.json"}));
}

TEST(PlayerRunOptions, PlaytestInputAndOutputFollowTheLaunchFolder)
{
    const std::filesystem::path base = "QA";
    const auto run = Parse({"--playtest", "route.json", "--playtest-output", "report.json"}, base);
    ASSERT_TRUE(run);
    EXPECT_EQ(run->PlaytestPath, base / "route.json");
    EXPECT_EQ(run->PlaytestOutputPath, base / "report.json");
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
    for (const char* flag : {"--hdr", "--hdr-mode", "--hdr-bit-depth", "--hdr-swapchain-bit-depth", "--allow-hdr-toggle"})
    {
        EXPECT_TRUE(Parse({flag})) << flag;
        EXPECT_FALSE(Parse({flag, "--headless"})) << flag;
    }
    for (const char* flag : {"--write-movie", "--screenshot", "--texture-list"})
    {
        EXPECT_FALSE(Parse({"--headless", flag, "out.file"})) << flag;
        EXPECT_TRUE(Parse({flag, "out.file"})) << flag << " is accepted in a windowed run";
    }
    EXPECT_TRUE(Parse({"--headless", "--file-open-list", "opened.txt"})) << "the file-open list needs no render device";
}

TEST(PlayerRunOptions, AFileFlagWithNoPathAfterItIsRefused)
{
    for (const char* flag : {"--write-movie", "--screenshot", "--texture-list", "--file-open-list"})
    {
        EXPECT_FALSE(Parse({flag})) << flag;
        EXPECT_FALSE(Parse({flag, "--silent-audio"})) << flag << " does not take the next flag as its path";
    }
    const std::optional<PlayerRunOptions> options =
        Parse({"--screenshot", "frame.png", "--texture-list", "textures.json", "--file-open-list", "opened.txt"});
    ASSERT_TRUE(options);
    EXPECT_EQ(options->ScreenshotPath, "frame.png");
    EXPECT_EQ(options->TextureListPath, "textures.json");
    EXPECT_EQ(options->FileOpenListPath, "opened.txt");
}

// The Player moves its working folder to the executable's folder before it writes an output file.
TEST(PlayerRunOptions, ARelativeOutputPathIsTakenFromTheLaunchFolder)
{
    struct OutputFlag
    {
        const char* Flag;
        std::filesystem::path PlayerRunOptions::* Path;
    };
    const std::filesystem::path launch = std::filesystem::temp_directory_path() / "launch";
    // An ASCII path, so that the argument has the same bytes in every code page.
    const std::filesystem::path absolute = launch.root_path() / "elsewhere" / "out.file";
    const std::string absoluteArgument = absolute.string();
    for (const auto& [flag, path] : {OutputFlag{"--screenshot", &PlayerRunOptions::ScreenshotPath},
                                     OutputFlag{"--texture-list", &PlayerRunOptions::TextureListPath},
                                     OutputFlag{"--file-open-list", &PlayerRunOptions::FileOpenListPath}})
    {
        const std::optional<PlayerRunOptions> relative = Parse({flag, "out.file"}, launch);
        ASSERT_TRUE(relative) << flag;
        EXPECT_EQ((*relative).*path, launch / "out.file") << flag;

        const std::optional<PlayerRunOptions> given = Parse({flag, absoluteArgument.c_str()}, launch);
        ASSERT_TRUE(given) << flag;
        EXPECT_EQ((*given).*path, absolute) << flag << " keeps an absolute path as given";

        const std::optional<PlayerRunOptions> unknownLaunch = Parse({flag, "out.file"});
        ASSERT_TRUE(unknownLaunch) << flag;
        EXPECT_EQ((*unknownLaunch).*path, "out.file") << flag << " keeps the path as given without a launch folder";
    }

    const std::optional<PlayerRunOptions> off = Parse({}, launch);
    ASSERT_TRUE(off);
    EXPECT_TRUE(off->ScreenshotPath.empty() && off->TextureListPath.empty() && off->FileOpenListPath.empty())
        << "without a flag no output path is set";
}

TEST(PlayerRunOptions, SilentAudioFlagSelectsSilentAndDefaultSelectsDevice)
{
    EXPECT_EQ(OutputOf({}), Audio::AudioOutput::Device);
    EXPECT_EQ(OutputOf({"--silent-audio"}), Audio::AudioOutput::Silent);
    EXPECT_EQ(OutputOf({"--headless", "--silent-audio"}), Audio::AudioOutput::Silent);
}

TEST(PlayerRunOptions, StartUnfocusedOnlyWithTheFlag)
{
    const std::optional<PlayerRunOptions> focused = Parse({"--quit-after", "600"});
    ASSERT_TRUE(focused);
    EXPECT_FALSE(focused->StartUnfocused) << "without the flag the window takes the focus, as before";

    const std::optional<PlayerRunOptions> unfocused = Parse({"--start-unfocused", "--quit-after", "600"});
    ASSERT_TRUE(unfocused);
    EXPECT_TRUE(unfocused->StartUnfocused);
}

TEST(PlayerRunOptions, ABenchmarkTakesItsPlanAndItsResultPath)
{
    const auto launch = std::filesystem::temp_directory_path();
    const std::optional<PlayerRunOptions> options =
        Parse({"--benchmark", "plan.json", "--benchmark-output", "result.json"}, launch);
    ASSERT_TRUE(options);
    EXPECT_EQ(options->BenchmarkPlanPath, launch / "plan.json");
    EXPECT_EQ(options->BenchmarkOutputPath, launch / "result.json");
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
    const auto launch = std::filesystem::temp_directory_path();
    const auto options = Parse({"--config", "my.config", "--asset-root", "Assets", "--screenshot", "-frame.png",
                                "--write-movie", "clip.mp4"}, launch);
    ASSERT_TRUE(options);
    EXPECT_EQ(options->ScreenshotPath, launch / "-frame.png");
    EXPECT_EQ(options->MoviePath, launch / "clip.mp4");
    EXPECT_EQ(options->ConfigPath, launch / "my.config");
    EXPECT_EQ(options->AssetRoot, launch / "Assets");
}

TEST(PlayerRunOptions, BenchmarkOutputCannotOverwriteItsPlan)
{
    EXPECT_FALSE(Parse({"--benchmark", "tour.json", "--benchmark-output", "./tour.json"}));
}

TEST(PlayerRunOptions, TerrainPatchRequiresAPathAndARenderDevice)
{
    const auto root = std::filesystem::current_path();
    const auto options = Parse({"--terrain-patch", "hill.json"}, root);
    ASSERT_TRUE(options);
    EXPECT_EQ(options->TerrainPatch, root / "hill.json");
    EXPECT_FALSE(Parse({"--terrain-patch"}));
    EXPECT_FALSE(Parse({"--terrain-patch", "hill.json", "--headless"}));
}
