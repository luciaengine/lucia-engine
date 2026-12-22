#include "Audio/AudioScriptApi.h"
#include "Audio/AudioSystem.h"
#include "Audio/AudioTypes.h"
#include "Assets/AssetManager.h"

#include <gtest/gtest.h>

namespace
{

using namespace GameEngine;
using namespace GameEngine::Audio;

class AudioScriptApiTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        AudioSystemConfig cfg;
        cfg.output = AudioOutput::Silent;
        cfg.maxVoices = 16;
        ASSERT_TRUE(m_Audio.Initialize(cfg));
    }

    void TearDown() override
    {
        m_Audio.Shutdown();
    }

    AssetManager m_Assets;
    AudioSystem m_Audio{m_Assets};
};

TEST_F(AudioScriptApiTest, BusVolumeMuteAndReverbRoundTrip)
{
    Script::SetBusVolume(m_Audio, 0, 0.42f);
    EXPECT_NEAR(Script::GetBusVolume(m_Audio, 0), 0.42f, 1e-4f);

    Script::SetBusVolume(m_Audio, 1, 2.5f);
    EXPECT_FLOAT_EQ(Script::GetBusVolume(m_Audio, 1), 1.0f);

    Script::SetBusVolume(m_Audio, 1, -0.5f);
    EXPECT_FLOAT_EQ(Script::GetBusVolume(m_Audio, 1), 0.0f);

    EXPECT_FALSE(Script::IsMasterMuted(m_Audio));
    Script::SetMasterMuted(m_Audio, true);
    EXPECT_TRUE(Script::IsMasterMuted(m_Audio));
    EXPECT_NEAR(Script::GetBusVolume(m_Audio, 0), 0.42f, 1e-4f);
    Script::SetMasterMuted(m_Audio, false);
    EXPECT_FALSE(Script::IsMasterMuted(m_Audio));

    Script::ReverbParameters rev{0.7f, 0.35f, 0.25f};
    Script::SetReverb(m_Audio, rev);
    const Script::ReverbParameters got = Script::GetReverb(m_Audio);
    EXPECT_NEAR(got.roomSize, 0.7f, 1e-4f);
    EXPECT_NEAR(got.damping, 0.35f, 1e-4f);
    EXPECT_NEAR(got.wetMix, 0.25f, 1e-4f);
}

TEST_F(AudioScriptApiTest, InvalidVoiceHandlesAreSafeNoOps)
{
    const Script::AudioVoice none{};
    EXPECT_FALSE(Script::IsAlive(m_Audio, none));
    EXPECT_FALSE(Script::IsPlaying(m_Audio, none));
    EXPECT_FALSE(Script::IsPaused(m_Audio, none));
    EXPECT_FLOAT_EQ(Script::GetVoiceVolume(m_Audio, none), 0.0f);
    EXPECT_FLOAT_EQ(Script::GetVoicePitch(m_Audio, none), 0.0f);
    EXPECT_FLOAT_EQ(Script::GetVoicePan(m_Audio, none), 0.0f);
    EXPECT_FLOAT_EQ(Script::GetVoiceLowPassCutoffHz(m_Audio, none), 20000.0f);

    Script::SetVoiceVolume(m_Audio, none, 0.5f);
    Script::SetVoicePitch(m_Audio, none, 1.5f);
    Script::SetVoicePan(m_Audio, none, -0.5f);
    Script::SetVoiceLowPassCutoffHz(m_Audio, none, 1000.0f);
    Script::SetVoice3D(m_Audio, none, Mathematics::WorldPosition(1.0, 2.0, 3.0), Mathematics::Vector3(0.0f, 0.0f, 0.0f));
    Script::Pause(m_Audio, none);
    Script::Resume(m_Audio, none);
    Script::Stop(m_Audio, none);
    Script::StopAll(m_Audio);
    EXPECT_EQ(Script::GetAliveVoiceCount(m_Audio), 0u);
}

TEST_F(AudioScriptApiTest, Play2DAndPlay3DControlVoiceStateAndStop)
{
    const GUID missingClip = GUID::Generate();
    Script::AudioPlayOptions opts;
    opts.volume = 0.6f;
    opts.pitch = 1.25f;
    opts.pan = -0.3f;
    opts.bus = 0;

    const Script::AudioVoice voice = Script::Play2D(m_Audio, missingClip, opts);
    // An unregistered GUID fails async load cleanly and never leaves a dangling voice.
    EXPECT_FALSE(Script::IsAlive(m_Audio, voice));
    EXPECT_FLOAT_EQ(Script::GetVoiceVolume(m_Audio, voice), 0.0f);
    Script::Stop(m_Audio, voice);

    const Script::AudioVoice v3d = Script::Play3D(
        m_Audio, missingClip, Mathematics::WorldPosition(10.0, 2.0, -5.0),
        Mathematics::Vector3(1.0f, 0.0f, 0.0f), opts, 0);
    EXPECT_FALSE(Script::IsAlive(m_Audio, v3d));
    Script::SetVoice3D(m_Audio, v3d, Mathematics::WorldPosition(20.0, 3.0, -5.0),
                       Mathematics::Vector3(0.0f, 0.0f, 0.0f), 0);
    Script::StopAll(m_Audio);
    EXPECT_EQ(Script::GetAliveVoiceCount(m_Audio), 0u);

    EXPECT_GE(Script::GetBusMeterLevel(m_Audio, 0), 0.0f);
    EXPECT_GE(Script::GetOutputLatencyMs(m_Audio), 0.0f);
}

} // namespace
