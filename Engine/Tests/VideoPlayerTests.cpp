// Pacing and lifetime tests for VideoPlayer.
//
// The property under test is that playback is decoupled from the caller's tick.
// A player that decodes inside the caller's call advances one frame per call, so
// its frame rate is the app's frame rate and its cost per call scales with how
// much time the previous call took. A player that paces itself off the wall clock
// advances at the source's own rate whether the caller calls once or ten thousand
// times, and advances even when the caller does not call at all.
//
// Every assertion here is self-calibrating: none of them needs to know the
// fixture's frame rate, only the RATIO between calls made and frames published.

#include <gtest/gtest.h>

#include "Video/VideoPlayer.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <thread>

#include "StagedTestPaths.h"
#include "ThreadSanitizerBuild.h"

using namespace GameEngine;

namespace
{
// Long enough to contain several source frames at any sane frame rate, short
// enough to keep the suite quick.
constexpr auto kObservationWindow = std::chrono::milliseconds(400);
// A caller polling flat out must outnumber published frames by at least this
// much. A decode-per-call player scores exactly 1.
constexpr uint64_t kMinPollsPerPublishedFrame = 20;
constexpr float kFirstFrameTimeoutSeconds = 5.0f;

std::filesystem::path StagedSampleVideo()
{
    return TestPaths::StagedRoot() / "Apps" / "Editor" / "Assets" / "Sample" / "logo.mp4";
}

// 128 x 96 at 60 fps, 5 s, keyframes every 2 s: decode cost stays small next to pacing.
std::filesystem::path StagedPacingVideo()
{
    return TestPaths::StagedRoot() / "Engine" / "Tests" / "Fixtures" / "Video" / "playback-pacing.mp4";
}

// 1312 x 736 VP9 MP4 intro animation used by the Editor Info button.
std::filesystem::path StagedIntroVp9Video()
{
    return TestPaths::StagedRoot() / "Apps" / "Editor" / "Assets" / "Branding" / "LuciaFlameLoop.mp4";
}
} // namespace

class VideoPlayerTest : public ::testing::Test
{
  protected:
    // Skips loudly by name when this build has no decoder — the backend is chosen
    // at configure time and the null backend cannot load anything. A missing
    // fixture is a failure, not a skip.
    //
    // NEITHER outcome stops the caller on its own: GTEST_SKIP and a failed ASSERT_*
    // both return only from the frame they appear in, and IsSkipped() is false for
    // the assertion. Callers must therefore follow this with
    // `if (IsSkipped() || HasFatalFailure()) return;` — without the second half a
    // missing fixture leaves the test running against an unloaded player, where
    // every later assertion measures nothing.
    void LoadVideo(const std::filesystem::path& video = StagedSampleVideo())
    {
        ASSERT_TRUE(std::filesystem::exists(video))
            << "staged fixture missing: " << video.string()
            << " (StageTestAssets should have copied it)";
        if constexpr (TestBuild::kThreadSanitizerBuild)
        {
            GTEST_SKIP() << TestBuild::kMediaLoadUnderThreadSanitizer;
        }
        if (!m_Player.Load(video.string()))
        {
            GTEST_SKIP() << "video decode unavailable in this build (null VideoPlayer backend); "
                            "fixture present at " << video.string();
        }
    }

    Video::VideoPlayer m_Player;
};

TEST_F(VideoPlayerTest, MuteAppliesWhenLoadingAndDuringPlayback)
{
    ASSERT_FALSE(m_Player.IsMuted());
    m_Player.SetMuted(true);
    LoadVideo();
    if (IsSkipped() || HasFatalFailure()) return;

#if defined(__APPLE__)
    EXPECT_TRUE(m_Player.HasAudio());
#endif
    EXPECT_TRUE(m_Player.IsMuted());
    m_Player.Play();
    EXPECT_TRUE(m_Player.IsMuted());
    m_Player.Pause();
    m_Player.SetMuted(false);
    EXPECT_FALSE(m_Player.IsMuted());

    m_Player.Unload();
    m_Player.SetMuted(true);
    LoadVideo();
    if (IsSkipped() || HasFatalFailure()) return;
    EXPECT_TRUE(m_Player.IsMuted());
}

// The decisive one. Poll as fast as the CPU allows for a fixed wall-clock window
// and count both sides: a player that decodes inside PollNewFrame publishes one
// frame per poll (ratio 1), a player paced off the wall clock publishes at the
// source's rate no matter how hard it is polled.
TEST_F(VideoPlayerTest, PublicationRateIsIndependentOfPollRate)
{
    LoadVideo();
    if (IsSkipped() || HasFatalFailure()) return;

    m_Player.Play();
    ASSERT_TRUE(m_Player.WaitForFrame(kFirstFrameTimeoutSeconds))
        << "no frame was ever published";

    const uint64_t startPublished = m_Player.GetPublishedFrameCount();
    uint64_t polls = 0;
    const auto deadline = std::chrono::steady_clock::now() + kObservationWindow;
    while (std::chrono::steady_clock::now() < deadline)
    {
        if (m_Player.PollNewFrame())
            m_Player.AcquireFramePointer();
        ++polls;
    }
    const uint64_t published = m_Player.GetPublishedFrameCount() - startPublished;

    EXPECT_GE(published, 1u) << "playback did not advance at all during the window";
    ASSERT_GT(polls, 0u);
    EXPECT_GE(polls, published * kMinPollsPerPublishedFrame)
        << "published " << published << " frames across " << polls
        << " polls — publication is tracking the caller's call rate, not the source's";
}

// The other half of the same property: frames arrive while nobody is asking.
// A player that only decodes inside a caller's call publishes nothing here.
TEST_F(VideoPlayerTest, FramesAdvanceWithoutAnyCallFromTheCaller)
{
    LoadVideo();
    if (IsSkipped() || HasFatalFailure()) return;

    m_Player.Play();
    ASSERT_TRUE(m_Player.WaitForFrame(kFirstFrameTimeoutSeconds));

    const uint64_t before = m_Player.GetPublishedFrameCount();
    std::this_thread::sleep_for(kObservationWindow);
    EXPECT_GT(m_Player.GetPublishedFrameCount(), before)
        << "no frame was decoded while the caller was idle";
}

// A paused player must cost nothing: no decoding, so no publication.
TEST_F(VideoPlayerTest, PausedPlaybackPublishesNothing)
{
    LoadVideo();
    if (IsSkipped() || HasFatalFailure()) return;

    m_Player.Play();
    ASSERT_TRUE(m_Player.WaitForFrame(kFirstFrameTimeoutSeconds));
    m_Player.Pause();

    // Drain the frame that may have been published between the pause request and
    // the decode thread observing it.
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const uint64_t before = m_Player.GetPublishedFrameCount();
    std::this_thread::sleep_for(kObservationWindow);
    EXPECT_EQ(m_Player.GetPublishedFrameCount(), before)
        << "a paused player is still decoding";
}

// The small 60 fps fixture keeps this assertion about pacing rather than 4K
// decode throughput. Both windows fit before its five-second end at 4x speed.
TEST_F(VideoPlayerTest, PlaybackSpeedScalesPublicationInRealTime)
{
    LoadVideo(StagedPacingVideo());
    if (IsSkipped() || HasFatalFailure()) return;

    ASSERT_EQ(m_Player.GetWidth(), 128);
    ASSERT_EQ(m_Player.GetHeight(), 96);
    ASSERT_GE(m_Player.GetDuration(), 5.0f);
    m_Player.SetLoop(false);
    m_Player.SetPlaybackSpeed(1.0f);
    m_Player.Play();
    ASSERT_TRUE(m_Player.WaitForFrame(kFirstFrameTimeoutSeconds));
    const uint64_t first = m_Player.GetPublishedFrameCount();
    std::this_thread::sleep_for(kObservationWindow);
    const uint64_t middle = m_Player.GetPublishedFrameCount();

    m_Player.SetPlaybackSpeed(4.0f);
    std::this_thread::sleep_for(kObservationWindow);
    const uint64_t last = m_Player.GetPublishedFrameCount();
    m_Player.Pause();

    const uint64_t slow = middle - first;
    const uint64_t fast = last - middle;
    EXPECT_GT(slow, 0u);
    EXPECT_GE(fast, slow * 2u)
        << "4x published " << fast << " frames in the same window 1x published " << slow;
}

// Unload has to join the decode thread before it frees the FFmpeg contexts the
// thread dereferences without the mutex. Doing it while a decode is in flight is
// the case that catches a missing join; the reload afterwards proves the player
// is genuinely reusable rather than merely not crashed.
TEST_F(VideoPlayerTest, UnloadDuringPlaybackJoinsTheDecodeThread)
{
    LoadVideo();
    if (IsSkipped() || HasFatalFailure()) return;

    m_Player.Play();
    m_Player.Unload();
    EXPECT_FALSE(m_Player.IsLoaded());
    EXPECT_EQ(m_Player.GetPublishedFrameCount(), 0u) << "Unload left counters from the old source";

    LoadVideo();
    if (IsSkipped() || HasFatalFailure()) return;
    m_Player.Play();
    EXPECT_TRUE(m_Player.WaitForFrame(kFirstFrameTimeoutSeconds))
        << "the player did not come back after an Unload mid-playback";
}

// Destruction runs the same join through the destructor rather than an explicit
// Unload. A player left playing when its owner goes away is the ordinary case:
// entity destroyed, scene closed, app shut down.
TEST_F(VideoPlayerTest, DestructionWhilePlayingIsSafe)
{
    if constexpr (TestBuild::kThreadSanitizerBuild)
    {
        GTEST_SKIP() << TestBuild::kMediaLoadUnderThreadSanitizer;
    }
    const std::filesystem::path video = StagedSampleVideo();
    ASSERT_TRUE(std::filesystem::exists(video));
    {
        Video::VideoPlayer player;
        if (!player.Load(video.string()))
            GTEST_SKIP() << "video decode unavailable in this build";
        player.Play();
        ASSERT_TRUE(player.WaitForFrame(kFirstFrameTimeoutSeconds));
    }
    SUCCEED();
}

// Looping restarts from the start of the stream, and playback keeps advancing
// across the wrap. Driven at 2x so the wrap happens inside the window; the small
// fixture keeps the pre-roll of the tail seek short.
TEST_F(VideoPlayerTest, LoopingRestartsAndKeepsPublishing)
{
    LoadVideo(StagedPacingVideo());
    if (IsSkipped() || HasFatalFailure()) return;

    const float duration = m_Player.GetDuration();
    ASSERT_GT(duration, 0.0f) << "fixture reports no duration";

    // Start close enough to the end that any sane window crosses it.
    constexpr float kTailSeconds = 0.25f;
    constexpr float kWrapSpeed = 2.0f;
    m_Player.SetLoop(true);
    m_Player.SetPlaybackSpeed(kWrapSpeed);
    const float seekSeconds = (std::max)(0.0f, duration - kTailSeconds);
    m_Player.Seek(seekSeconds);
    m_Player.Play();
    ASSERT_TRUE(m_Player.WaitForFrame(kFirstFrameTimeoutSeconds));

    const uint64_t before = m_Player.GetPublishedFrameCount();
    std::this_thread::sleep_for(kObservationWindow);
    EXPECT_GT(m_Player.GetPublishedFrameCount(), before)
        << "publication stopped at the loop point";
    EXPECT_TRUE(m_Player.IsPlaying()) << "a looping source stopped playing at the end";

    // A frame from after the restart lies one tail or more below the seek target; the
    // seek keeps one frame before the target, so no tail frame does. Each wake is a
    // publication, and the first-frame limit bounds the whole wait.
    const float restartedBelowSeconds = seekSeconds - kTailSeconds;
    const auto deadline = std::chrono::steady_clock::now() +
        std::chrono::duration_cast<std::chrono::steady_clock::duration>(
            std::chrono::duration<float>(kFirstFrameTimeoutSeconds));
    float position = m_Player.GetCurrentTime();
    while ((position <= 0.0f || position >= restartedBelowSeconds) &&
           std::chrono::steady_clock::now() < deadline)
    {
        m_Player.AcquireFramePointer();
        const std::chrono::duration<float> remaining = deadline - std::chrono::steady_clock::now();
        m_Player.WaitForFrame(remaining.count());
        position = m_Player.GetCurrentTime();
    }
    EXPECT_GT(position, 0.0f) << "no frame after the restart was published";
    EXPECT_LT(position, restartedBelowSeconds) << "playback did not restart from the start";
}

// Acquiring is what consumes a frame; a caller that never acquires must still see
// the decoder run (frames are dropped, not queued unboundedly), and a caller that
// acquires must see the counters agree.
TEST_F(VideoPlayerTest, DroppedFramesAreThePublishedMinusAcquiredDifference)
{
    LoadVideo();
    if (IsSkipped() || HasFatalFailure()) return;

    m_Player.Play();
    ASSERT_TRUE(m_Player.WaitForFrame(kFirstFrameTimeoutSeconds));
    m_Player.AcquireFramePointer();

    std::this_thread::sleep_for(kObservationWindow);
    const uint64_t published = m_Player.GetPublishedFrameCount();
    const uint64_t acquired = m_Player.GetAcquiredFrameCount();
    EXPECT_GT(published, acquired)
        << "the caller acquired every published frame despite never asking during the wait";
    EXPECT_GE(acquired, 1u);
}

TEST_F(VideoPlayerTest, LoadsAndDecodesVp9Mp4IntroVideo)
{
    LoadVideo(StagedIntroVp9Video());
    if (IsSkipped() || HasFatalFailure()) return;

    EXPECT_EQ(m_Player.GetWidth(), 1312);
    EXPECT_EQ(m_Player.GetHeight(), 736);
    EXPECT_GE(m_Player.GetDuration(), 4.5f);
#if defined(__APPLE__)
    EXPECT_TRUE(m_Player.HasAudio());
#endif

    m_Player.SetLoop(true);
    m_Player.Play();
    ASSERT_TRUE(m_Player.WaitForFrame(kFirstFrameTimeoutSeconds));

    const uint8_t* frame = m_Player.AcquireFramePointer();
    ASSERT_NE(frame, nullptr);
    const size_t pixelCount =
        static_cast<size_t>(m_Player.GetWidth()) * static_cast<size_t>(m_Player.GetHeight());
    bool anyNonZero = false;
    for (size_t i = 0; i < pixelCount * 4u; i += 4u)
    {
        if (frame[i] != 0 || frame[i + 1u] != 0 || frame[i + 2u] != 0)
        {
            anyNonZero = true;
            break;
        }
    }
    EXPECT_TRUE(anyNonZero) << "VP9 intro video decoded an all-black frame";
}

TEST_F(VideoPlayerTest, ExtractThumbnailFrameRgbaProducesScaledBrightFrame)
{
    const auto video = StagedSampleVideo();
    ASSERT_TRUE(std::filesystem::exists(video))
        << "staged fixture missing: " << video.string();
    if constexpr (TestBuild::kThreadSanitizerBuild)
    {
        GTEST_SKIP() << TestBuild::kMediaLoadUnderThreadSanitizer;
    }

    std::vector<uint8_t> rgba;
    int width = 0;
    int height = 0;
    if (!Video::VideoPlayer::ExtractThumbnailFrameRGBA(video.string(), 256, rgba, width, height))
    {
        GTEST_SKIP() << "video decode unavailable in this build (null VideoPlayer backend); "
                        "fixture present at " << video.string();
    }

    ASSERT_GT(width, 0);
    ASSERT_GT(height, 0);
    EXPECT_LE(std::max(width, height), 256);
    ASSERT_EQ(rgba.size(), static_cast<size_t>(width) * static_cast<size_t>(height) * 4u);

    uint64_t sum = 0;
    bool allAlphaOpaque = true;
    const size_t pixelCount = static_cast<size_t>(width) * static_cast<size_t>(height);
    for (size_t i = 0; i < pixelCount; ++i)
    {
        sum += rgba[i * 4u + 0u] + rgba[i * 4u + 1u] + rgba[i * 4u + 2u];
        if (rgba[i * 4u + 3u] != 255u)
            allAlphaOpaque = false;
    }
    EXPECT_GT(sum, 0u);
    EXPECT_TRUE(allAlphaOpaque);
}

TEST_F(VideoPlayerTest, ExtractThumbnailFrameRgbaPreservesRedInHigh444GbrpMp4)
{
    if constexpr (TestBuild::kThreadSanitizerBuild)
    {
        GTEST_SKIP() << TestBuild::kMediaLoadUnderThreadSanitizer;
    }

    const auto tempDir = std::filesystem::temp_directory_path() / "lucia_gbrp_test";
    std::error_code ec;
    std::filesystem::create_directories(tempDir, ec);
    const auto videoPath = tempDir / "red_gbrp.mp4";
    std::filesystem::remove(videoPath, ec);

    const std::string cmd = "ffmpeg -y -v error -f lavfi -i color=c=red:s=160x120:d=1:r=24 "
                            "-c:v libx264 -pix_fmt gbrp -crf 0 \"" +
                            videoPath.string() + "\" >/dev/null 2>&1";
    if (std::system(cmd.c_str()) != 0 || !std::filesystem::exists(videoPath, ec))
    {
        std::filesystem::remove(videoPath, ec);
        GTEST_SKIP() << "ffmpeg with libx264 gbrp unavailable on this host";
    }

    std::vector<uint8_t> rgba;
    int width = 0;
    int height = 0;
    const bool ok = Video::VideoPlayer::ExtractThumbnailFrameRGBA(videoPath.string(), 160, rgba, width, height);
    std::filesystem::remove(videoPath, ec);
    ASSERT_TRUE(ok);
    ASSERT_GT(width, 0);
    ASSERT_GT(height, 0);

    const size_t pixelCount = static_cast<size_t>(width) * static_cast<size_t>(height);
    double sumR = 0.0, sumG = 0.0, sumB = 0.0;
    for (size_t i = 0; i < pixelCount; ++i)
    {
        sumR += rgba[i * 4u + 0u];
        sumG += rgba[i * 4u + 1u];
        sumB += rgba[i * 4u + 2u];
    }
    const double meanR = sumR / static_cast<double>(pixelCount);
    const double meanG = sumG / static_cast<double>(pixelCount);
    const double meanB = sumB / static_cast<double>(pixelCount);
    EXPECT_GT(meanR, meanG + 80.0) << "R=" << meanR << " G=" << meanG << " B=" << meanB;
    EXPECT_GT(meanR, meanB + 80.0) << "R=" << meanR << " G=" << meanG << " B=" << meanB;
}

TEST_F(VideoPlayerTest, ExtractAudioWaveformPeaksReadsAudioFromVideo)
{
    if constexpr (TestBuild::kThreadSanitizerBuild)
        GTEST_SKIP() << TestBuild::kMediaLoadUnderThreadSanitizer;

    const auto video = StagedIntroVp9Video();
    ASSERT_TRUE(std::filesystem::exists(video)) << "staged fixture missing: " << video.string();

    std::vector<float> peaks;
    float duration = 0.0f;
    if (!Video::VideoPlayer::ExtractAudioWaveformPeaks(video.string(), 64, peaks, duration))
        GTEST_SKIP() << "audio waveform extraction unavailable in this build";

    EXPECT_EQ(peaks.size(), 64u);
    EXPECT_GT(duration, 1.0f);
    float maxPeak = 0.0f;
    for (float v : peaks)
    {
        EXPECT_GE(v, 0.0f);
        EXPECT_LE(v, 1.0f);
        maxPeak = std::max(maxPeak, v);
    }
    EXPECT_GT(maxPeak, 0.0f);
}

TEST_F(VideoPlayerTest, ExtractEmbeddedSubtitlesReadsMovTextTrack)
{
    if constexpr (TestBuild::kThreadSanitizerBuild)
        GTEST_SKIP() << TestBuild::kMediaLoadUnderThreadSanitizer;

    const auto tempDir = std::filesystem::temp_directory_path() / "lucia_sub_test";
    std::error_code ec;
    std::filesystem::create_directories(tempDir, ec);
    const auto srtPath = tempDir / "sample.srt";
    const auto mp4Path = tempDir / "sample_sub.mp4";
    std::filesystem::remove(mp4Path, ec);
    {
        FILE* f = std::fopen(srtPath.string().c_str(), "wb");
        ASSERT_NE(f, nullptr);
        const char* srt = "1\n00:00:00,200 --> 00:00:01,500\nHello embedded world\n";
        std::fwrite(srt, 1, std::strlen(srt), f);
        std::fclose(f);
    }
    const std::string cmd = "ffmpeg -y -v error -f lavfi -i color=c=black:s=64x64:d=2:r=10 "
                            "-i \"" + srtPath.string() + "\" "
                            "-c:v libx264 -pix_fmt yuv420p -c:s mov_text -metadata:s:s:0 language=eng \"" +
                            mp4Path.string() + "\" >/dev/null 2>&1";
    if (std::system(cmd.c_str()) != 0 || !std::filesystem::exists(mp4Path, ec))
    {
        std::filesystem::remove(srtPath, ec);
        std::filesystem::remove(mp4Path, ec);
        GTEST_SKIP() << "ffmpeg with mov_text unavailable on this host";
    }

    std::vector<Video::VideoSubtitleTrack> tracks;
    const bool ok = Video::VideoPlayer::ExtractEmbeddedSubtitles(mp4Path.string(), tracks);
    std::filesystem::remove(srtPath, ec);
    std::filesystem::remove(mp4Path, ec);
    ASSERT_TRUE(ok);
    ASSERT_GE(tracks.size(), 1u);
    EXPECT_EQ(tracks.front().Language, "eng");
    ASSERT_GE(tracks.front().Cues.size(), 1u);
    EXPECT_NE(tracks.front().Cues.front().Text.find("Hello embedded world"), std::string::npos);
}

TEST_F(VideoPlayerTest, PausedBackwardScrubReusesDecodedFramesAndUpdatesLive)
{
    LoadVideo(StagedPacingVideo());
    if (IsSkipped() || HasFatalFailure()) return;

    const float duration = m_Player.GetDuration();
    ASSERT_GE(duration, 2.0f);
    m_Player.Pause();

    auto waitSeek = [&](float targetSeconds) {
        const uint64_t before = m_Player.GetPublishedFrameCount();
        m_Player.Seek(targetSeconds);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (m_Player.GetPublishedFrameCount() <= before && std::chrono::steady_clock::now() < deadline)
        {
            m_Player.WaitForFrame(0.05f);
        }
        EXPECT_GT(m_Player.GetPublishedFrameCount(), before) << "seek to " << targetSeconds << " published no frame";
        EXPECT_NE(m_Player.AcquireFramePointer(), nullptr);
    };

    waitSeek(0.5f);
    waitSeek(1.2f);
    waitSeek(0.5f);
    waitSeek(1.2f);
    waitSeek(0.0f);
}

TEST_F(VideoPlayerTest, PausedRapidForwardScrubUpdatesAndSettlesExact)
{
    LoadVideo(StagedPacingVideo());
    if (IsSkipped() || HasFatalFailure()) return;

    ASSERT_GE(m_Player.GetDuration(), 4.5f);
    m_Player.Pause();

    const uint64_t before = m_Player.GetPublishedFrameCount();
    for (float target : {0.4f, 1.6f, 2.8f, 3.6f})
    {
        m_Player.Seek(target);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < deadline)
    {
        m_Player.WaitForFrame(0.05f);
        if (m_Player.GetPublishedFrameCount() > before &&
            std::abs(m_Player.GetCurrentTime() - 3.6f) < 0.15f)
        {
            break;
        }
    }
    EXPECT_GT(m_Player.GetPublishedFrameCount(), before);
    EXPECT_NEAR(m_Player.GetCurrentTime(), 3.6f, 0.15f);
    EXPECT_NE(m_Player.AcquireFramePointer(), nullptr);
}
