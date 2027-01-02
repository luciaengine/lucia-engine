#include <gtest/gtest.h>

#include "Audio2FaceBridge.h"
#include "Audio2FaceComponent.h"
#include "Audio2FaceFormantSolver.h"
#include "Audio2FaceSceneSchema.h"
#include "Audio2FaceSystem.h"
#include "Audio2FaceWavLoader.h"

#include "Animation/Facial/FacialChannel.h"
#include "Components/Rendering/MorphTargetWeights.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Scene/SceneSchemaRegistry.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <numbers>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Audio2Face;

namespace
{

constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;

void AppendLe16(std::vector<uint8>& out, uint16 v)
{
    out.push_back(static_cast<uint8>(v & 0xFFu));
    out.push_back(static_cast<uint8>((v >> 8u) & 0xFFu));
}

void AppendLe32(std::vector<uint8>& out, uint32 v)
{
    out.push_back(static_cast<uint8>(v & 0xFFu));
    out.push_back(static_cast<uint8>((v >> 8u) & 0xFFu));
    out.push_back(static_cast<uint8>((v >> 16u) & 0xFFu));
    out.push_back(static_cast<uint8>((v >> 24u) & 0xFFu));
}

std::vector<uint8> MakeStereoPcm16Wav(uint32 sampleRateHz, uint32 frames, float freqHz)
{
    const uint16 channels = 2u;
    const uint16 bitsPerSample = 16u;
    const uint32 dataSize = frames * channels * (bitsPerSample / 8u);
    std::vector<uint8> wav;
    wav.reserve(44u + dataSize);
    const char riff[4] = {'R', 'I', 'F', 'F'};
    wav.insert(wav.end(), riff, riff + 4);
    AppendLe32(wav, 36u + dataSize);
    const char waveFmt[8] = {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '};
    wav.insert(wav.end(), waveFmt, waveFmt + 8);
    AppendLe32(wav, 16u);
    AppendLe16(wav, 1u); // PCM
    AppendLe16(wav, channels);
    AppendLe32(wav, sampleRateHz);
    AppendLe32(wav, sampleRateHz * channels * 2u);
    AppendLe16(wav, channels * 2u);
    AppendLe16(wav, bitsPerSample);
    const char dataTag[4] = {'d', 'a', 't', 'a'};
    wav.insert(wav.end(), dataTag, dataTag + 4);
    AppendLe32(wav, dataSize);

    for (uint32 i = 0u; i < frames; ++i)
    {
        const float s = 0.5f * std::sin(kTwoPi * freqHz * static_cast<float>(i) / static_cast<float>(sampleRateHz));
        const int16 pcm = static_cast<int16>(std::lround(s * 32767.0f));
        AppendLe16(wav, static_cast<uint16>(pcm));
        AppendLe16(wav, static_cast<uint16>(pcm));
    }
    return wav;
}

std::vector<float> MakeTone(float freqHz, uint32 count, uint32 sr = 16000u, float amp = 0.45f)
{
    std::vector<float> pcm(count, 0.0f);
    for (uint32 i = 0u; i < count; ++i)
        pcm[i] = amp * std::sin(kTwoPi * freqHz * static_cast<float>(i) / static_cast<float>(sr));
    return pcm;
}

} // namespace

TEST(Audio2FaceTests, EnvelopeProviderAndSmoothingDriveJawAndMouthChannels)
{
    EnvelopeLipSyncProvider provider(2.0f);
    Audio2FaceEvaluator evaluator(0.5f);

    const std::array<float, 4> loudSamples = {0.5f, -0.5f, 0.5f, -0.5f};
    AudioPcmFrame loudFrame;
    loudFrame.Samples = loudSamples;

    Animation::FacialPose first;
    ASSERT_TRUE(evaluator.Update(provider, loudFrame, first));
    EXPECT_NEAR(first.GetWeight(Animation::FacialChannel::JawOpen), 0.5f, 1e-4f);
    EXPECT_NEAR(first.GetWeight(Animation::FacialChannel::MouthFunnel), 0.175f, 1e-4f);

    Animation::FacialPose second;
    ASSERT_TRUE(evaluator.Update(provider, loudFrame, second));
    EXPECT_NEAR(second.GetWeight(Animation::FacialChannel::JawOpen), 0.75f, 1e-4f);

    AudioPcmFrame emptyFrame;
    Animation::FacialPose unchanged;
    EXPECT_FALSE(evaluator.Update(provider, emptyFrame, unchanged));
    EXPECT_NEAR(unchanged.GetWeight(Animation::FacialChannel::JawOpen), 0.75f, 1e-4f);

    evaluator.Reset();
    EXPECT_NEAR(evaluator.GetCurrentPose().GetWeight(Animation::FacialChannel::JawOpen), 0.0f, 1e-6f);
}

TEST(Audio2FaceTests, WavDecoderResamplesStereoToMono16kHz)
{
    const auto wavBytes = MakeStereoPcm16Wav(48000u, 4800u, 440.0f);
    LoadedWavAudio decoded;
    std::string err;
    ASSERT_TRUE(DecodeWavBytesMono16kHz(wavBytes, decoded, &err)) << err;
    EXPECT_EQ(decoded.OriginalSampleRateHz, 48000u);
    EXPECT_EQ(decoded.OriginalChannels, 2u);
    EXPECT_EQ(decoded.SampleRateHz, 16000u);
    EXPECT_EQ(decoded.Samples.size(), 1600u);
    EXPECT_NEAR(decoded.DurationSeconds, 0.1f, 0.005f);
}

TEST(Audio2FaceTests, FormantAnalyzerSeparatesVowelFricativeAndSilence)
{
    const auto vowelA = MakeTone(500.0f, 1024u);
    const auto fricativeS = MakeTone(4400.0f, 1024u);
    const std::vector<float> silence(1024u, 0.0f);

    const auto fVowel = AnalyzeAudioFormants({vowelA, 16000u, 1u});
    const auto fFric = AnalyzeAudioFormants({fricativeS, 16000u, 1u});
    const auto fSil = AnalyzeAudioFormants({silence, 16000u, 1u});

    EXPECT_GT(fVowel.LowBandEnergy, fVowel.HighBandEnergy);
    EXPECT_GT(fFric.HighBandEnergy, fFric.LowBandEnergy);
    EXPECT_GT(fFric.FricativeScore, fVowel.FricativeScore);
    EXPECT_NEAR(fSil.RmsEnergy, 0.0f, 1e-6f);

    Animation::FacialPose pVowel, pFric, pSil;
    MapFormantsToVisemes(fVowel, 3.2f, pVowel);
    MapFormantsToVisemes(fFric, 3.2f, pFric);
    MapFormantsToVisemes(fSil, 3.2f, pSil);

    EXPECT_GT(pVowel.GetWeight(Animation::FacialChannel::JawOpen), pFric.GetWeight(Animation::FacialChannel::JawOpen));
    EXPECT_GT(pFric.GetWeight(Animation::FacialChannel::MouthClose), pVowel.GetWeight(Animation::FacialChannel::MouthClose));
    EXPECT_NEAR(pSil.GetWeight(Animation::FacialChannel::JawOpen), 0.0f, 1e-6f);
}

TEST(Audio2FaceTests, EmotionModulatorAndPgdSolverRespectBoundsAndSymmetry)
{
    Animation::FacialPose base;
    base.Reset();
    Audio2EmotionWeights joy;
    joy.Neutral = 0.0f;
    joy.Joy = 1.0f;
    ApplyEmotionModulation(joy, 1.0f, base);
    EXPECT_GT(base.GetWeight(Animation::FacialChannel::MouthSmileLeft), 0.5f);
    EXPECT_GT(base.GetWeight(Animation::FacialChannel::MouthSmileRight), 0.5f);

    // Asymmetric input exceeding [0, 1] should be shrunk, symmetrized, and clamped.
    Animation::FacialPose asymmetric;
    asymmetric.Reset();
    asymmetric.SetWeight(Animation::FacialChannel::MouthSmileLeft, 1.0f);
    asymmetric.SetWeight(Animation::FacialChannel::MouthSmileRight, 0.0f);

    Animation::FacialPose prev;
    prev.Reset();

    Audio2FaceSolverConfig cfg;
    cfg.RegularizationL2 = 0.25f;
    cfg.SymmetryCoupling = 1.0f;
    cfg.AttackSmoothing = 0.0f;
    cfg.ReleaseSmoothing = 0.0f;
    cfg.PgdIterations = 6u;

    Animation::FacialPose solved;
    SolveBlendshapesPgd(asymmetric, prev, cfg, solved);
    for (float w : solved.Weights)
    {
        EXPECT_GE(w, 0.0f);
        EXPECT_LE(w, 1.0f);
    }
    EXPECT_GT(solved.GetWeight(Animation::FacialChannel::MouthSmileRight), 0.1f);
    EXPECT_LT(solved.GetWeight(Animation::FacialChannel::MouthSmileLeft), 0.9f);
}

TEST(Audio2FaceTests, JsonSerializationRoundTripsAndSystemWritesMorphTargets)
{
    Animation::FacialPose pose;
    pose.Reset();
    pose.SetWeight(Animation::FacialChannel::JawOpen, 0.62f);
    pose.SetWeight(Animation::FacialChannel::MouthSmileLeft, 0.41f);
    pose.SetWeight(Animation::FacialChannel::EyeBlinkRight, 0.80f);

    const std::string json = SerializeFacialPoseJson(pose, 0.5f);
    Animation::FacialPose parsed;
    std::string err;
    ASSERT_TRUE(ParseAudio2FaceResponseJson(json, parsed, &err)) << err;
    EXPECT_NEAR(parsed.GetWeight(Animation::FacialChannel::JawOpen), 0.62f, 1e-3f);
    EXPECT_NEAR(parsed.GetWeight(Animation::FacialChannel::MouthSmileLeft), 0.41f, 1e-3f);
    EXPECT_NEAR(parsed.GetWeight(Animation::FacialChannel::EyeBlinkRight), 0.80f, 1e-3f);

    RegisterAudio2FaceSceneSchemas();
    ASSERT_TRUE(Scene::SceneSchemaRegistry::HasRegistered("Audio2Face"));

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    Components::MorphTargetWeights morph{};
    morph.weightCount = 52u;
    const uint32 initialVersion = morph.version;
    world.AddComponentImmediate(entity, morph);

    Components::Audio2Face comp{};
    comp.UseSyntheticSpeech = true;
    comp.EmotionJoy = 0.8f;
    world.AddComponentImmediate(entity, comp);

    Audio2FaceSystem system;
    ASSERT_TRUE(system.HasScheduledWork(world));
    system.Update(world, 0.033f);

    const auto* updatedMorph = world.GetComponent<Components::MorphTargetWeights>(entity);
    ASSERT_NE(updatedMorph, nullptr);
    EXPECT_GT(updatedMorph->version, initialVersion);
    EXPECT_EQ(updatedMorph->weightCount, 52u);
    EXPECT_GT(updatedMorph->weights[static_cast<size_t>(Animation::FacialChannel::JawOpen)], 0.0f);

    const auto* schema = Scene::SceneSchemaRegistry::Find("Audio2Face");
    ASSERT_NE(schema, nullptr);
    std::vector<std::string> lines;
    const Scene::SceneWriteContext wCtx = Scene::SceneWriteContext::WithoutWorld();
    schema->Serialize(world, entity, wCtx, lines);
    EXPECT_FALSE(lines.empty());

    const ECS::EntityHandle copy = world.CreateEntity();
    Scene::SceneReadContext rCtx{};
    for (const std::string& line : lines)
    {
        const size_t eq = line.find('=');
        ASSERT_NE(eq, std::string::npos);
        const std::string key = line.substr(std::string("Audio2Face.").size(), eq - std::string("Audio2Face.").size() - 1u);
        const std::string val = line.substr(eq + 2u);
        EXPECT_TRUE(schema->ApplyProperty(world, copy, rCtx, key, val, &err)) << key << "=" << val << " err=" << err;
    }
    const auto* copiedComp = world.GetComponent<Components::Audio2Face>(copy);
    ASSERT_NE(copiedComp, nullptr);
    EXPECT_NEAR(copiedComp->EmotionJoy, 0.8f, 1e-3f);

    Audio2FaceSystem::ReleaseEntity(world.GetWorldId(), entity);
}
