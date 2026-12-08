#include <gtest/gtest.h>

#include "Animation/AnimationTimeline.h"
#include "Assets/TimelineAsset.h"
#include "ECS/World.h"
#include "Engine/Rendering/TimelinePlayback.h"
#include "Assets/AssetManager.h"
#include "Assets/AudioAsset.h"
#include "Audio/AudioOutputProbe.h"
#include "Audio/AudioSystem.h"
#include "Audio/AudioTestTone.h"
#include "Components/Audio/AudioListener.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECSModules/Audio/Systems/AudioListenerSystem.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"

using namespace GameEngine;
using namespace GameEngine::Engine::Renderer;

TEST(TimelinePlaybackTests, DispatchesRegisteredMethodCallbacks)
{
    ClearTimelineMethodCallbacks();

    bool invoked = false;
    RegisterTimelineMethodCallback("OnTest", [&](ECS::World&, ECS::EntityHandle, const Animation::TimelineMethodEvent& event)
    {
        invoked = true;
        EXPECT_EQ(event.MethodName, "OnTest");
        EXPECT_EQ(event.Arguments, "payload");
    });

    ECS::World world;
    const ECS::EntityHandle root = world.Create().GetHandle();
    Animation::TimelineMethodEvent event;
    event.MethodName = "OnTest";
    event.Arguments = "payload";
    DispatchTimelineMethodEvents(world, root, {event});
    EXPECT_TRUE(invoked);

    ClearTimelineMethodCallbacks();
}

TEST(TimelinePlaybackTests, ReusesTracksUntilTheTimelineDocumentChanges)
{
    TimelineAsset asset({}, {});
    asset.SetDocument({{"schemaVersion", 1}});
    const auto first = asset.GetPlaybackTimeline();
    ASSERT_TRUE(first);
    EXPECT_EQ(first, asset.GetPlaybackTimeline());
    asset.SetDocument({{"schemaVersion", 2}});
    const auto next = asset.GetPlaybackTimeline();
    ASSERT_TRUE(next);
    EXPECT_NE(first, next);
    EXPECT_EQ(first->SchemaVersion, 1);
    EXPECT_EQ(next->SchemaVersion, 2);
    asset.SetDocument(nlohmann::json::parse(R"({"tracks":[{"type":15}]})"));
    EXPECT_FALSE(asset.GetPlaybackTimeline());
    EXPECT_TRUE(asset.GetDocument().is_object());
    asset.Unload();
    EXPECT_FALSE(asset.GetPlaybackTimeline());
}

namespace
{

// 300 km out, two adjacent 32-bit values are 31.25 mm apart.
constexpr double kFarOut = 300000.0;
// The listener's offset from the layout's base on X and Z. 300 km out its 32-bit value rounds down
// by 14 mm, and the value of an entity kEventDistance ahead rounds up by 14.25 mm.
constexpr double kListenerOffset = 0.014;
constexpr double kListenerHeight = 1.7;
constexpr float32 kEventDistance = 1.503f;
// Inside the default falloff's first meter the voice plays at its full level; past it the level is
// that level divided by the distance.
constexpr float32 kReferenceDistance = 0.9f;
constexpr float32 kDistanceTolerance = 0.001f;
// A 5 s tone: the one-shot voice of an event outlasts its measurement.
constexpr uint32 kEventToneFrames = 40000;
// Blocks discarded after a voice starts, so that the gain's smoothing does not count.
constexpr uint64 kSettleBlocks = 4;
// 8 blocks of 512 frames hold the tone's whole repeat (1200 output frames) several times.
constexpr uint64 kMeasureBlocks = 8;
constexpr auto kBlockWaitTimeout = std::chrono::seconds(3);

// A timeline's audio event through ApplyTimelineEvaluation into an AudioSystem on the Silent output.
// The output capture gives the level of the mix, and the level gives the distance the mixer heard.
class TimelineAudioPlacementTests : public ::testing::Test
{
  protected:
    void TearDown() override
    {
        if (m_Audio)
        {
            m_Audio->SetOutputCaptureCallback(nullptr);
            m_Audio->Shutdown();
        }
    }

    // Returns why the instrument did not start, or nullptr when it is ready.
    const char* StartAudio()
    {
        // The asset manager is not initialized: the clip below is resolved from memory.
        m_Assets = std::make_unique<AssetManager>();
        m_Audio = std::make_unique<Audio::AudioSystem>(*m_Assets);
        Audio::AudioSystemConfig config{};
        config.maxVoices = 8;
        config.maxListeners = 1;
        config.output = Audio::AudioOutput::Silent;
        if (!m_Audio->Initialize(config))
            return "the audio system did not initialize on the Silent output";
        m_Audio->SetOutputCaptureCallback(
            [probe = &m_Probe](const float* samples, std::uint32_t frames, std::uint32_t channels, std::uint32_t)
            { probe->OnBlock(samples, frames, channels); });
        if (!m_Probe.WaitForBlocks(1, kBlockWaitTimeout))
            return "the output capture never fired on the null backend";

        m_ClipGuid = GUID::Generate();
        m_Clip = std::make_shared<AudioAsset>(m_ClipGuid, std::filesystem::path("timeline-audio-event-tone.wav"));
        EXPECT_TRUE(m_Clip->LoadFromData(AudioTestSupport::MakeTestToneWav(kEventToneFrames)));
        EXPECT_TRUE(m_Audio->ResolveClip(*m_Clip).IsValid());

        m_Listener = m_World.CreateHandle(Components::AudioListener{}, Components::WorldTransform{});
        m_Root = m_World.CreateHandle(Components::WorldTransform{});
        return nullptr;
    }

    void MoveTo(ECS::EntityHandle entity, const Mathematics::WorldPosition& position)
    {
        m_World.GetComponentForWrite<Components::WorldTransform>(entity)->Position = position;
    }

    // Fires one audio event on the root entity at `position` and returns the level of its voice
    // in the mix; negative when the event started no voice or the device stopped. The voice stops.
    float32 LevelOfAnEventAt(const Mathematics::WorldPosition& position)
    {
        MoveTo(m_Root, position);
        GameEngine::Engine::Audio::AudioListenerSystem(m_Audio.get()).Update(m_World, 0.016f);

        Animation::TimelineEvaluationResult evaluation;
        Animation::TimelineAudioEvent event;
        event.AudioGuid = m_ClipGuid;
        evaluation.AudioEvents.push_back(event);

        const std::vector<ECS::EntityHandle> subtree{m_Root};
        std::vector<Audio::AudioEmitterHandle> voices;
        TimelinePlaybackApplyContext context;
        context.world = &m_World;
        context.rootEntity = m_Root;
        context.assetManager = m_Assets.get();
        context.audioSystem = m_Audio.get();
        context.subtree = &subtree;
        context.activeVoices = &voices;
        ApplyTimelineEvaluation(evaluation, context);
        if (voices.size() != 1 || !m_Audio->IsPlaying(voices.front()))
            return -1.0f;

        float32 level = -1.0f;
        if (m_Probe.WaitForBlocks(kSettleBlocks, kBlockWaitTimeout))
        {
            m_Probe.ResetPeaks();
            if (m_Probe.WaitForBlocks(kMeasureBlocks, kBlockWaitTimeout))
                level = m_Probe.MaxPeak.load();
        }
        m_Audio->Stop(voices.front());
        return level;
    }

    // Destruction order (reverse of declaration): the world, audio, then assets.
    std::unique_ptr<AssetManager> m_Assets;
    std::unique_ptr<Audio::AudioSystem> m_Audio;
    ECS::World m_World;
    AudioTestSupport::OutputProbe m_Probe;
    GUID m_ClipGuid;
    std::shared_ptr<AudioAsset> m_Clip;
    ECS::EntityHandle m_Listener;
    ECS::EntityHandle m_Root;
};

} // namespace

TEST_F(TimelineAudioPlacementTests, AnAudioEventIsHeardAtItsEntityAtTheOriginAnd300KilometersOut)
{
    if (const char* unavailable = StartAudio())
        FAIL() << unavailable;
    const Mathematics::Vector3 kAhead{0.0f, 0.0f, 1.0f};

    for (const double base : {0.0, kFarOut})
    {
        SCOPED_TRACE(::testing::Message() << "layout base " << base << " m");
        const Mathematics::WorldPosition listener{base + kListenerOffset, kListenerHeight, base + kListenerOffset};
        MoveTo(m_Listener, listener);

        const float32 reference = LevelOfAnEventAt(listener + kAhead * kReferenceDistance);
        ASSERT_GT(reference, 0.0f) << "the event inside the first meter must reach the capture";
        const float32 level = LevelOfAnEventAt(listener + kAhead * kEventDistance);
        ASSERT_GT(level, 0.0f) << "the event must reach the capture";

        EXPECT_NEAR(reference / level, kEventDistance, kDistanceTolerance)
            << "the distance at which the mixer heard the event, in meters";
    }
}
