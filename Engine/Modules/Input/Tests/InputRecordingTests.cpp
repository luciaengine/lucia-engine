#include "Input/InputRecording.h"

#include <gtest/gtest.h>

using namespace GameEngine;
using namespace GameEngine::Input;

TEST(InputRecordingTests, RoundTripAndMarkerSeek)
{
    InputRecording rec{};
    rec.Name = "SmokeRun";
    rec.Seed = 1337;
    rec.RecordEvent(RecordedInputEvent{0, RecordedEventKind::Key, 87, 1, 0, 0.0f, 0.0f, {}});
    rec.RecordMarker(2, "checkpoint_a");
    rec.RecordEvent(RecordedInputEvent{3, RecordedEventKind::MouseMove, 0, 0, 0, 12.0f, -4.0f, {}});
    rec.RecordCheckpoint(1, 0xABC123ULL);
    rec.RecordCheckpoint(3, 0xDEF456ULL);
    rec.TotalFrames = 5;

    InputRecording loaded{};
    std::string err;
    ASSERT_TRUE(InputRecording::FromJsonString(rec.ToJsonString(), loaded, &err)) << err;
    EXPECT_EQ(loaded.Name, "SmokeRun");
    EXPECT_EQ(loaded.Seed, 1337u);
    ASSERT_EQ(loaded.Events.size(), 3u);
    ASSERT_EQ(loaded.Checkpoints.size(), 2u);

    uint64 frame = 0;
    EXPECT_TRUE(loaded.FindMarkerFrame("checkpoint_a", frame));
    EXPECT_EQ(frame, 2u);

    InputReplayController replay;
    replay.Load(&loaded);
    ASSERT_TRUE(replay.RunToMarker("checkpoint_a"));

    std::vector<RecordedInputEvent> events;
    uint64 hash0 = 0;
    EXPECT_TRUE(replay.StepFrame(events, &hash0));
    EXPECT_EQ(events.size(), 1u);
    uint64 hash1 = 0xABC123ULL;
    EXPECT_TRUE(replay.StepFrame(events, &hash1));
    EXPECT_EQ(replay.State(), ReplayState::Paused);
    EXPECT_EQ(replay.CurrentFrame(), 2u);
}

TEST(InputRecordingTests, PausesOnFirstDivergence)
{
    InputRecording rec{};
    rec.TotalFrames = 4;
    rec.RecordCheckpoint(1, 0x1111ULL);
    rec.RecordCheckpoint(2, 0x2222ULL);

    InputReplayController replay;
    replay.Load(&rec);
    replay.Play();

    std::vector<RecordedInputEvent> events;
    uint64 ok = 0x1111ULL;
    EXPECT_TRUE(replay.StepFrame(events, &ok));
    uint64 bad = 0x9999ULL;
    EXPECT_FALSE(replay.StepFrame(events, &bad));
    EXPECT_TRUE(replay.HasDiverged());
    EXPECT_EQ(replay.LastDivergence().FrameIndex, 1u);
    EXPECT_EQ(replay.LastDivergence().ExpectedHash, 0x1111ULL);
    EXPECT_EQ(replay.LastDivergence().ActualHash, 0x9999ULL);
}

TEST(InputRecordingTests, EvaluatesFrameTimeBudgets)
{
    std::vector<float64> samples;
    for (int i = 1; i <= 100; ++i)
        samples.push_back(static_cast<float64>(i) * 0.2); // 0.2 .. 20.0 ms

    FrameBudgetSpec loose{12.0, 20.0, 20.0, 25.0};
    const auto pass = FrameBudgetEvaluator::Evaluate(samples, loose);
    EXPECT_TRUE(pass.Passed);
    EXPECT_NEAR(pass.P50Ms, 10.0, 0.01);
    EXPECT_NEAR(pass.P95Ms, 19.0, 0.01);

    FrameBudgetSpec tight{12.0, 16.6, 0.0, 0.0};
    const auto fail = FrameBudgetEvaluator::Evaluate(samples, tight);
    EXPECT_FALSE(fail.Passed);
    EXPECT_FALSE(fail.FailureReason.empty());
}
