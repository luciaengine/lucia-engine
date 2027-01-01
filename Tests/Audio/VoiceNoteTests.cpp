#include "Audio/AudioDecoderConfig.h"
#include "Audio/VoiceNote.h"
#include "Platform/MicrophoneAccess.h"

#include <gtest/gtest.h>

#include <limits>
#include <vector>

namespace GameEngine::Audio
{
TEST(VoiceNote, ARecordedMinuteEncodesAsBoundedMonoPcmAndDecodesInMemory)
{
    std::vector<float> samples(VoiceNote::kMaxFrames);
    samples[1] = -1.5f;
    samples.back() = 0.25f;
    const auto bytes = VoiceNote::Encode(samples);
    ASSERT_EQ(bytes.size(), 44u + 2u * samples.size());
    auto config = MakeDecoderConfig();
    ma_decoder decoder{};
    ASSERT_EQ(ma_decoder_init_memory(bytes.data(), bytes.size(), &config, &decoder), MA_SUCCESS);
    EXPECT_EQ(decoder.outputChannels, 1u);
    EXPECT_EQ(decoder.outputSampleRate, VoiceNote::kSampleRate);
    ma_uint64 frames = 0;
    EXPECT_EQ(ma_decoder_read_pcm_frames(&decoder, samples.data(), samples.size(), &frames), MA_SUCCESS);
    ma_decoder_uninit(&decoder);
    EXPECT_EQ(frames, samples.size());
    EXPECT_NEAR(samples[1], -1, 0.0001f);
    EXPECT_NEAR(samples.back(), 0.25f, 0.0001f);
    samples.push_back(1);
    EXPECT_TRUE(VoiceNote::Encode(samples).empty());
    EXPECT_TRUE(VoiceNote::Encode({}).empty());
    samples.resize(2000);
    samples[10] = std::numeric_limits<float>::quiet_NaN();
    EXPECT_TRUE(VoiceNote::Encode(samples).empty());
}

TEST(VoiceNote, CancellationAndAnInvalidAttachmentLeaveNoRecordingOrAudioDevice)
{
    VoiceNote note;
    EXPECT_EQ(note.Poll(), VoiceNote::Phase::Idle);
    note.Finish();
    note.Play(std::make_shared<std::string>("not an audio stream"));
    EXPECT_EQ(note.Poll(), VoiceNote::Phase::Error);
    EXPECT_FALSE(note.Error().empty());
    note.Cancel();
    EXPECT_TRUE(note.TakeRecording().empty());
    EXPECT_EQ(note.Poll(), VoiceNote::Phase::Idle);
#if defined(__APPLE__) && !defined(GE_PLATFORM_MOBILE)
    ASSERT_FALSE(Platform::MicrophoneLaunchError(Platform::MicrophoneUse::Recording).empty());
    note.Record();
    EXPECT_EQ(note.Poll(), VoiceNote::Phase::Error);
    EXPECT_NE(note.Error().find("Finder"), std::string::npos);
    note.Cancel();
#endif
    EXPECT_EQ(note.Seconds(), 0u);
}
} // namespace GameEngine::Audio
