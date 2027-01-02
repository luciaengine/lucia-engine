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

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <sstream>
#include <string>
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

Audio2EmotionWeights MakeSingleEmotion(Audio2EmotionChannel channel, float value)
{
    std::array<float, kEmotionChannelCount> arr{};
    arr[static_cast<size_t>(channel)] = value;
    return Audio2EmotionWeights::FromArray(arr);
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

TEST(Audio2FaceTests, AllTenUpstreamEmotionsDriveDistinctFacialChannels)
{
    using Animation::FacialChannel;

    const auto evalEmotion = [](Audio2EmotionChannel ch) {
        Animation::FacialPose pose;
        pose.Reset();
        ApplyEmotionModulation(MakeSingleEmotion(ch, 1.0f), 1.0f, pose);
        return pose;
    };

    const auto pAmazement = evalEmotion(Audio2EmotionChannel::Amazement);
    EXPECT_GT(pAmazement.GetWeight(FacialChannel::BrowOuterUpLeft), 0.5f);
    EXPECT_GT(pAmazement.GetWeight(FacialChannel::EyeWideLeft), 0.5f);

    const auto pAnger = evalEmotion(Audio2EmotionChannel::Anger);
    EXPECT_GT(pAnger.GetWeight(FacialChannel::BrowDownLeft), 0.6f);
    EXPECT_GT(pAnger.GetWeight(FacialChannel::JawForward), 0.2f);

    const auto pCheekiness = evalEmotion(Audio2EmotionChannel::Cheekiness);
    EXPECT_GT(pCheekiness.GetWeight(FacialChannel::MouthSmileRight), pCheekiness.GetWeight(FacialChannel::MouthSmileLeft));
    EXPECT_GT(pCheekiness.GetWeight(FacialChannel::MouthDimpleRight), 0.4f);

    const auto pDisgust = evalEmotion(Audio2EmotionChannel::Disgust);
    EXPECT_GT(pDisgust.GetWeight(FacialChannel::NoseSneerLeft), 0.6f);
    EXPECT_GT(pDisgust.GetWeight(FacialChannel::MouthUpperUpLeft), 0.5f);

    const auto pFear = evalEmotion(Audio2EmotionChannel::Fear);
    EXPECT_GT(pFear.GetWeight(FacialChannel::EyeWideLeft), 0.6f);
    EXPECT_GT(pFear.GetWeight(FacialChannel::MouthStretchLeft), 0.4f);

    const auto pGrief = evalEmotion(Audio2EmotionChannel::Grief);
    EXPECT_GT(pGrief.GetWeight(FacialChannel::BrowInnerUp), 0.7f);
    EXPECT_GT(pGrief.GetWeight(FacialChannel::MouthFrownLeft), 0.6f);
    EXPECT_GT(pGrief.GetWeight(FacialChannel::MouthShrugLower), 0.4f);

    const auto pJoy = evalEmotion(Audio2EmotionChannel::Joy);
    EXPECT_GT(pJoy.GetWeight(FacialChannel::MouthSmileLeft), 0.6f);
    EXPECT_GT(pJoy.GetWeight(FacialChannel::CheekSquintLeft), 0.4f);

    const auto pOutOfBreath = evalEmotion(Audio2EmotionChannel::OutOfBreath);
    EXPECT_GT(pOutOfBreath.GetWeight(FacialChannel::JawOpen), 0.4f);
    EXPECT_GT(pOutOfBreath.GetWeight(FacialChannel::CheekPuff), 0.2f);
    EXPECT_GT(pOutOfBreath.GetWeight(FacialChannel::TongueOut), 0.05f);

    const auto pPain = evalEmotion(Audio2EmotionChannel::Pain);
    EXPECT_GT(pPain.GetWeight(FacialChannel::EyeSquintLeft), 0.6f);
    EXPECT_GT(pPain.GetWeight(FacialChannel::BrowDownLeft), 0.5f);
    EXPECT_GT(pPain.GetWeight(FacialChannel::NoseSneerLeft), 0.4f);

    const auto pSadness = evalEmotion(Audio2EmotionChannel::Sadness);
    EXPECT_GT(pSadness.GetWeight(FacialChannel::BrowInnerUp), 0.5f);
    EXPECT_GT(pSadness.GetWeight(FacialChannel::MouthFrownLeft), 0.5f);
}

TEST(Audio2FaceTests, EmotionPostProcessTopKContrastPreferredAndTransition)
{
    // 1. Top-K MaxEmotions pruning: 6 non-zero emotions pruned to top 2.
    Audio2EmotionWeights sixActive{};
    sixActive.Joy = 0.90f;
    sixActive.Anger = 0.70f;
    sixActive.Fear = 0.50f;
    sixActive.Sadness = 0.40f;
    sixActive.Disgust = 0.30f;
    sixActive.Pain = 0.20f;

    EmotionPostProcessParams topKParams{};
    topKParams.EmotionStrength = 1.0f;
    topKParams.EmotionContrast = 1.0f;
    topKParams.MaxEmotions = 2;
    topKParams.EnablePreferredEmotion = false;

    EmotionPostProcessor procTopK;
    const Audio2EmotionWeights pruned = procTopK.Process(sixActive, Audio2EmotionWeights{}, topKParams, 0.033f);
    EXPECT_GT(pruned.Joy, 0.8f);
    EXPECT_GT(pruned.Anger, 0.6f);
    EXPECT_NEAR(pruned.Fear, 0.0f, 1e-6f);
    EXPECT_NEAR(pruned.Sadness, 0.0f, 1e-6f);
    EXPECT_NEAR(pruned.Disgust, 0.0f, 1e-6f);
    EXPECT_NEAR(pruned.Pain, 0.0f, 1e-6f);

    // 2. Contrast power curve sharpens dominant emotion relative to minor emotion.
    Audio2EmotionWeights pair{};
    pair.Joy = 0.80f;
    pair.Sadness = 0.20f;

    EmotionPostProcessParams lowContrast{};
    lowContrast.EmotionStrength = 1.0f;
    lowContrast.EmotionContrast = 0.4f;
    lowContrast.MaxEmotions = 10;

    EmotionPostProcessParams highContrast = lowContrast;
    highContrast.EmotionContrast = 2.5f;

    EmotionPostProcessor procLow, procHigh;
    const auto outLow = procLow.Process(pair, pair, lowContrast, 0.033f);
    const auto outHigh = procHigh.Process(pair, pair, highContrast, 0.033f);
    EXPECT_GT(outHigh.Joy, outLow.Joy);
    EXPECT_LT(outHigh.Sadness, outLow.Sadness);

    // 3. Preferred emotion blending + temporal transition smoothing.
    EmotionPostProcessParams prefParams{};
    prefParams.EmotionStrength = 1.0f;
    prefParams.EmotionContrast = 1.0f;
    prefParams.MaxEmotions = 10;
    prefParams.LiveBlendCoef = 0.0f;
    prefParams.LiveTransitionTime = 0.5f;
    prefParams.EnablePreferredEmotion = true;
    prefParams.PreferredEmotionStrength = 0.8f;

    const Audio2EmotionWeights inputFear = MakeSingleEmotion(Audio2EmotionChannel::Fear, 1.0f);
    const Audio2EmotionWeights prefJoy = MakeSingleEmotion(Audio2EmotionChannel::Joy, 1.0f);

    EmotionPostProcessor procPref;
    const auto frame0 = procPref.Process(inputFear, prefJoy, prefParams, 0.033f);
    EXPECT_NEAR(frame0.Joy, 0.8f, 1e-4f);
    EXPECT_NEAR(frame0.Fear, 0.2f, 1e-4f);

    // Switch input to Anger with preferred disabled; transition time keeps frame1 smooth.
    prefParams.EnablePreferredEmotion = false;
    const Audio2EmotionWeights inputAnger = MakeSingleEmotion(Audio2EmotionChannel::Anger, 1.0f);
    const auto frame1 = procPref.Process(inputAnger, prefJoy, prefParams, 0.05f);
    EXPECT_GT(frame1.Anger, 0.0f);
    EXPECT_LT(frame1.Anger, 0.3f);
    EXPECT_GT(frame1.Joy, 0.6f);
}

TEST(Audio2FaceTests, SkinEyesTongueAndTeethPostProcessingOffsetsWork)
{
    using Animation::FacialChannel;

    // 1. Skin post-processing: Upper/Lower face strength, BlinkOffset, EyelidOpenOffset, LipOpenOffset.
    Animation::FacialPose base;
    base.Reset();
    base.SetWeight(FacialChannel::BrowInnerUp, 0.60f);
    base.SetWeight(FacialChannel::JawOpen, 0.50f);
    base.SetWeight(FacialChannel::EyeBlinkLeft, 0.20f);
    base.SetWeight(FacialChannel::EyeBlinkRight, 0.20f);

    AnimatorSkinParams skin{};
    skin.SkinStrength = 1.0f;
    skin.UpperFaceStrength = 0.0f;
    skin.LowerFaceStrength = 1.5f;
    skin.BlinkStrength = 1.0f;
    skin.BlinkOffset = 0.35f;
    skin.LipOpenOffset = 0.10f;

    Animation::FacialPose skinPose = base;
    ApplySkinPostProcess(base, skin, 0.033f, skinPose);
    EXPECT_NEAR(skinPose.GetWeight(FacialChannel::BrowInnerUp), 0.0f, 1e-4f);
    EXPECT_GT(skinPose.GetWeight(FacialChannel::JawOpen), 0.8f);
    EXPECT_NEAR(skinPose.GetWeight(FacialChannel::EyeBlinkLeft), 0.55f, 1e-3f);

    // Negative LipOpenOffset seals mouth closed; positive EyelidOpenOffset widens eyelids.
    AnimatorSkinParams sealSkin{};
    sealSkin.EyelidOpenOffset = 0.50f;
    sealSkin.LipOpenOffset = -0.15f;
    Animation::FacialPose sealedPose = base;
    ApplySkinPostProcess(base, sealSkin, 0.033f, sealedPose);
    EXPECT_GT(sealedPose.GetWeight(FacialChannel::MouthClose), 0.2f);
    EXPECT_LT(sealedPose.GetWeight(FacialChannel::JawOpen), base.GetWeight(FacialChannel::JawOpen));
    EXPECT_GT(sealedPose.GetWeight(FacialChannel::EyeWideLeft), 0.2f);
    EXPECT_LT(sealedPose.GetWeight(FacialChannel::EyeBlinkLeft), base.GetWeight(FacialChannel::EyeBlinkLeft));

    // Upper/Lower face temporal smoothing retains previous pose when time constant is high.
    Animation::FacialPose zeroPrev;
    zeroPrev.Reset();
    AnimatorSkinParams smoothSkin{};
    smoothSkin.UpperFaceSmoothing = 0.1f;
    smoothSkin.LowerFaceSmoothing = 0.001f;
    Animation::FacialPose smoothPose = base;
    ApplySkinPostProcess(zeroPrev, smoothSkin, 0.033f, smoothPose);
    EXPECT_LT(smoothPose.GetWeight(FacialChannel::BrowInnerUp), base.GetWeight(FacialChannel::BrowInnerUp) * 0.5f);
    EXPECT_NEAR(smoothPose.GetWeight(FacialChannel::JawOpen), base.GetWeight(FacialChannel::JawOpen), 1e-3f);

    // 2. Eyes post-processing: asymmetric L/R rotation offsets + deterministic SaccadeSeed.
    AnimatorEyesParams eyes{};
    eyes.EnableMicroSaccades = false;
    eyes.BlinkRatePerMin = 0.0f;
    eyes.LeftEyeRotOffsetX = 10.0f;
    eyes.LeftEyeRotOffsetY = 5.0f;
    eyes.RightEyeRotOffsetX = -10.0f;
    eyes.RightEyeRotOffsetY = -5.0f;
    Animation::FacialPose eyePose;
    eyePose.Reset();
    AnimatorAuxOutputs aux{};
    ApplyBlinksAndEyesPostProcess(1.0f, eyes, eyePose, &aux);
    EXPECT_NEAR(aux.LeftEyeYawDeg, 10.0f, 1e-3f);
    EXPECT_NEAR(aux.RightEyeYawDeg, -10.0f, 1e-3f);
    EXPECT_GT(eyePose.GetWeight(FacialChannel::EyeLookInLeft), 0.3f);
    EXPECT_GT(eyePose.GetWeight(FacialChannel::EyeLookInRight), 0.3f);
    EXPECT_GT(eyePose.GetWeight(FacialChannel::EyeLookUpLeft), 0.1f);
    EXPECT_GT(eyePose.GetWeight(FacialChannel::EyeLookDownRight), 0.1f);

    // Different SaccadeSeed produces distinct micro-saccades.
    AnimatorEyesParams saccA{};
    saccA.EnableMicroSaccades = true;
    saccA.SaccadeStrength = 1.0f;
    saccA.SaccadeSeed = 11;
    AnimatorEyesParams saccB = saccA;
    saccB.SaccadeSeed = 2077;
    AnimatorAuxOutputs auxA{}, auxB{};
    Animation::FacialPose poseA, poseB;
    poseA.Reset();
    poseB.Reset();
    ApplyBlinksAndEyesPostProcess(1.25f, saccA, poseA, &auxA);
    ApplyBlinksAndEyesPostProcess(1.25f, saccB, poseB, &auxB);
    EXPECT_GT(std::fabs(auxA.LeftEyeYawDeg - auxB.LeftEyeYawDeg) +
              std::fabs(auxA.LeftEyePitchDeg - auxB.LeftEyePitchDeg), 0.05f);

    // 3. Tongue & Teeth post-processing.
    AudioSpectralFeatures feat{};
    feat.RmsEnergy = 0.30f;
    feat.OpennessScore = 0.80f;
    AnimatorTongueParams tongue{};
    tongue.TongueStrength = 2.0f;
    tongue.TongueHeightOffset = 1.5f;
    tongue.TongueDepthOffset = 2.0f;
    AnimatorTeethParams teeth{};
    teeth.LowerTeethStrength = 1.5f;
    teeth.LowerTeethHeightOffset = -1.0f;
    teeth.LowerTeethDepthOffset = 1.5f;
    Animation::FacialPose ttPose;
    ttPose.Reset();
    ttPose.SetWeight(FacialChannel::JawOpen, 0.6f);
    AnimatorAuxOutputs ttAux{};
    ApplyTongueAndTeethPostProcess(feat, 3.2f, tongue, teeth, ttPose, &ttAux);
    EXPECT_GT(ttPose.GetWeight(FacialChannel::TongueOut), 0.4f);
    EXPECT_LT(ttAux.LowerTeethOffsetY, -0.02f);
    EXPECT_GT(ttAux.LowerTeethOffsetZ, 0.005f);
}

TEST(Audio2FaceTests, PgdSolverRespectsL1SparsityTemporalRegSymmetryAndBounds)
{
    using Animation::FacialChannel;

    // Asymmetric input with minor noise channel.
    Animation::FacialPose target;
    target.Reset();
    target.SetWeight(FacialChannel::MouthSmileLeft, 1.0f);
    target.SetWeight(FacialChannel::MouthSmileRight, 0.0f);
    target.SetWeight(FacialChannel::CheekPuff, 0.08f);

    Animation::FacialPose prev;
    prev.Reset();

    Audio2FaceSolverConfig cfg{};
    cfg.RegularizationL1 = 0.0f;
    cfg.RegularizationL2 = 0.25f;
    cfg.SymmetryCoupling = 1.0f;
    cfg.TemporalSmoothing = 0.0f;
    cfg.AttackSmoothing = 0.0f;
    cfg.ReleaseSmoothing = 0.0f;
    cfg.PgdIterations = 6u;

    Animation::FacialPose solvedNoL1;
    SolveBlendshapesPgd(target, prev, cfg, solvedNoL1);
    for (float w : solvedNoL1.Weights)
    {
        EXPECT_GE(w, 0.0f);
        EXPECT_LE(w, 1.0f);
    }
    EXPECT_GT(solvedNoL1.GetWeight(FacialChannel::MouthSmileRight), 0.1f);
    EXPECT_LT(solvedNoL1.GetWeight(FacialChannel::MouthSmileLeft), 0.9f);
    EXPECT_GT(solvedNoL1.GetWeight(FacialChannel::CheekPuff), 0.02f);

    // L1 sparsity suppresses small CheekPuff channel strictly to zero.
    Audio2FaceSolverConfig cfgL1 = cfg;
    cfgL1.RegularizationL1 = 0.25f;
    Animation::FacialPose solvedWithL1;
    SolveBlendshapesPgd(target, prev, cfgL1, solvedWithL1);
    EXPECT_NEAR(solvedWithL1.GetWeight(FacialChannel::CheekPuff), 0.0f, 1e-5f);
    EXPECT_LT(solvedWithL1.GetWeight(FacialChannel::MouthSmileLeft),
              solvedNoL1.GetWeight(FacialChannel::MouthSmileLeft));

    // Temporal regularization pulls solution closer to previous frame.
    Audio2FaceSolverConfig cfgTemporal = cfg;
    cfgTemporal.TemporalSmoothing = 0.9f;
    Animation::FacialPose solvedTemporal;
    SolveBlendshapesPgd(target, prev, cfgTemporal, solvedTemporal);
    EXPECT_LT(solvedTemporal.GetWeight(FacialChannel::MouthSmileLeft),
              solvedNoL1.GetWeight(FacialChannel::MouthSmileLeft));
}

TEST(Audio2FaceTests, CsvAndJsonCurveExportAndRequestJsonSerializeTenEmotions)
{
    Components::Audio2Face comp{};
    comp.UseSyntheticSpeech = true;
    comp.EmotionJoy = 0.7f;
    comp.EmotionAmazement = 0.3f;
    comp.ExportFps = 20.0f;

    const std::vector<Animation::FacialPose> frames = SampleFacialAnimationCurve(comp, 0.5f, comp.ExportFps, nullptr);
    ASSERT_EQ(frames.size(), 10u);

    const std::string json = SerializeFacialPoseStreamJson(frames, comp.ExportFps);
    EXPECT_NE(json.find("\"channelCount\":52"), std::string::npos);
    EXPECT_NE(json.find("\"frameCount\":10"), std::string::npos);
    EXPECT_NE(json.find("\"jawOpen\""), std::string::npos);

    const std::string csv = SerializeFacialPoseStreamCsv(frames, comp.ExportFps);
    std::istringstream csvStream(csv);
    std::string headerLine;
    ASSERT_TRUE(std::getline(csvStream, headerLine));
    EXPECT_EQ(headerLine.rfind("time,eyeBlinkLeft,", 0u), 0u);
    EXPECT_NE(headerLine.find(",tongueOut"), std::string::npos);
    const size_t commaCount = static_cast<size_t>(std::count(headerLine.begin(), headerLine.end(), ','));
    EXPECT_EQ(commaCount, Animation::FacialPose::kChannelCount);

    size_t dataRows = 0u;
    std::string line;
    while (std::getline(csvStream, line))
    {
        if (!line.empty())
            ++dataRows;
    }
    EXPECT_EQ(dataRows, frames.size());

    // File export round-trip for both CSV and JSON in temp directory.
    const std::filesystem::path tmpDir = std::filesystem::temp_directory_path() / "lucia_audio2face_test_export";
    const std::filesystem::path csvPath = tmpDir / "test_curve.csv";
    const std::filesystem::path jsonPath = tmpDir / "test_curve.json";
    std::string err;
    ASSERT_TRUE(ExportFacialPoseStreamFile(csvPath, frames, comp.ExportFps, true, &err)) << err;
    ASSERT_TRUE(ExportFacialPoseStreamFile(jsonPath, frames, comp.ExportFps, false, &err)) << err;
    EXPECT_TRUE(std::filesystem::exists(csvPath));
    EXPECT_TRUE(std::filesystem::exists(jsonPath));
    EXPECT_GT(std::filesystem::file_size(csvPath), 100u);
    EXPECT_GT(std::filesystem::file_size(jsonPath), 200u);
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);

    // 10-axis request JSON includes every upstream emotion key.
    const auto tone = MakeTone(500.0f, 64u);
    const std::string req = SerializeAudio2FaceRequestJson({tone, 16000u, 1u}, BuildEmotionWeightsFromComponent(comp));
    for (size_t i = 0u; i < kEmotionChannelCount; ++i)
    {
        const std::string key = std::string("\"") + EmotionChannelToString(static_cast<Audio2EmotionChannel>(i)) + "\":";
        EXPECT_NE(req.find(key), std::string::npos) << "Missing emotion key: " << key;
    }
}

TEST(Audio2FaceTests, JsonRoundTripTransportSystemAndFullSceneSchemaRoundTrip)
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
    comp.Enabled = true;
    comp.Playing = true;
    comp.Looping = false;
    comp.UseSyntheticSpeech = true;
    comp.DriveChildFaceRig = false;
    comp.PlaybackTime = 0.25f;
    comp.ExportFps = 60.0f;
    comp.SetWavPath("Audio/line_01.wav");
    comp.SetEndpoint("http://127.0.0.1:50051/a2f");

    comp.SkinStrength = 1.35f;
    comp.UpperFaceStrength = 0.85f;
    comp.LowerFaceStrength = 1.25f;
    comp.UpperFaceSmoothing = 0.025f;
    comp.LowerFaceSmoothing = 0.045f;
    comp.FaceMaskLevel = 0.55f;
    comp.FaceMaskSoftness = 0.12f;
    comp.BlinkStrength = 1.4f;
    comp.BlinkOffset = 0.15f;
    comp.EyelidOpenOffset = 0.22f;
    comp.LipOpenOffset = -0.05f;

    comp.TongueStrength = 1.8f;
    comp.TongueHeightOffset = 0.6f;
    comp.TongueDepthOffset = -0.4f;
    comp.LowerTeethStrength = 1.3f;
    comp.LowerTeethHeightOffset = 0.5f;
    comp.LowerTeethDepthOffset = -0.7f;

    comp.EyeballsStrength = 1.2f;
    comp.SaccadeStrength = 0.9f;
    comp.LeftEyeRotOffsetX = 3.5f;
    comp.LeftEyeRotOffsetY = -2.0f;
    comp.RightEyeRotOffsetX = -4.0f;
    comp.RightEyeRotOffsetY = 1.5f;
    comp.SaccadeSeed = 1337;
    comp.BlinkRatePerMin = 22.0f;
    comp.EnableMicroSaccades = false;

    comp.EmotionStrength = 0.82f;
    comp.EmotionContrast = 1.75f;
    comp.MaxEmotions = 4;
    comp.LiveBlendCoef = 0.45f;
    comp.LiveTransitionTime = 0.85f;
    comp.EnablePreferredEmotion = true;
    comp.PreferredEmotionStrength = 0.65f;
    comp.EmotionAmazement = 0.11f;
    comp.EmotionAnger = 0.22f;
    comp.EmotionCheekiness = 0.33f;
    comp.EmotionDisgust = 0.14f;
    comp.EmotionFear = 0.15f;
    comp.EmotionGrief = 0.16f;
    comp.EmotionJoy = 0.80f;
    comp.EmotionOutOfBreath = 0.18f;
    comp.EmotionPain = 0.19f;
    comp.EmotionSadness = 0.21f;

    comp.Gain = 4.1f;
    comp.RegularizationL1 = 0.12f;
    comp.RegularizationL2 = 0.21f;
    comp.SymmetryCoupling = 0.77f;
    comp.TemporalSmoothing = 0.31f;
    comp.TemplateBBSize = 62.5f;
    comp.StrengthLiveliness = 1.35f;
    comp.AttackSmoothing = 0.18f;
    comp.ReleaseSmoothing = 0.64f;

    world.AddComponentImmediate(entity, comp);

    Audio2FaceSystem system;
    ASSERT_TRUE(system.HasScheduledWork(world));
    system.Update(world, 0.033f);

    const auto* updatedMorph = world.GetComponent<Components::MorphTargetWeights>(entity);
    ASSERT_NE(updatedMorph, nullptr);
    EXPECT_GT(updatedMorph->version, initialVersion);
    EXPECT_EQ(updatedMorph->weightCount, 52u);
    EXPECT_GT(updatedMorph->weights[static_cast<size_t>(Animation::FacialChannel::JawOpen)], 0.0f);

    // Paused transport keeps PlaybackTime stationary.
    {
        auto* liveComp = world.GetComponentForWrite<Components::Audio2Face>(entity);
        ASSERT_NE(liveComp, nullptr);
        liveComp->Playing = false;
        const float frozenTime = liveComp->PlaybackTime;
        system.Update(world, 0.033f);
        EXPECT_NEAR(world.GetComponent<Components::Audio2Face>(entity)->PlaybackTime, frozenTime, 1e-6f);
    }

    // Full SceneSchema round-trip check across all persisted fields.
    const auto* schema = Scene::SceneSchemaRegistry::Find("Audio2Face");
    ASSERT_NE(schema, nullptr);
    std::vector<std::string> lines;
    const Scene::SceneWriteContext wCtx = Scene::SceneWriteContext::WithoutWorld();
    schema->Serialize(world, entity, wCtx, lines);
    EXPECT_GE(lines.size(), 50u);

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

    const auto* copied = world.GetComponent<Components::Audio2Face>(copy);
    ASSERT_NE(copied, nullptr);
    EXPECT_FALSE(copied->Playing);
    EXPECT_FALSE(copied->Looping);
    EXPECT_FALSE(copied->DriveChildFaceRig);
    EXPECT_NEAR(copied->ExportFps, 60.0f, 1e-3f);
    EXPECT_EQ(copied->GetWavPathView(), "Audio/line_01.wav");
    EXPECT_EQ(copied->GetEndpointView(), "http://127.0.0.1:50051/a2f");

    EXPECT_NEAR(copied->SkinStrength, 1.35f, 1e-3f);
    EXPECT_NEAR(copied->UpperFaceStrength, 0.85f, 1e-3f);
    EXPECT_NEAR(copied->LowerFaceStrength, 1.25f, 1e-3f);
    EXPECT_NEAR(copied->UpperFaceSmoothing, 0.025f, 1e-4f);
    EXPECT_NEAR(copied->LowerFaceSmoothing, 0.045f, 1e-4f);
    EXPECT_NEAR(copied->FaceMaskLevel, 0.55f, 1e-3f);
    EXPECT_NEAR(copied->FaceMaskSoftness, 0.12f, 1e-3f);
    EXPECT_NEAR(copied->BlinkStrength, 1.4f, 1e-3f);
    EXPECT_NEAR(copied->BlinkOffset, 0.15f, 1e-3f);
    EXPECT_NEAR(copied->EyelidOpenOffset, 0.22f, 1e-3f);
    EXPECT_NEAR(copied->LipOpenOffset, -0.05f, 1e-3f);

    EXPECT_NEAR(copied->TongueStrength, 1.8f, 1e-3f);
    EXPECT_NEAR(copied->TongueHeightOffset, 0.6f, 1e-3f);
    EXPECT_NEAR(copied->TongueDepthOffset, -0.4f, 1e-3f);
    EXPECT_NEAR(copied->LowerTeethStrength, 1.3f, 1e-3f);
    EXPECT_NEAR(copied->LowerTeethHeightOffset, 0.5f, 1e-3f);
    EXPECT_NEAR(copied->LowerTeethDepthOffset, -0.7f, 1e-3f);

    EXPECT_NEAR(copied->EyeballsStrength, 1.2f, 1e-3f);
    EXPECT_NEAR(copied->SaccadeStrength, 0.9f, 1e-3f);
    EXPECT_NEAR(copied->LeftEyeRotOffsetX, 3.5f, 1e-3f);
    EXPECT_NEAR(copied->LeftEyeRotOffsetY, -2.0f, 1e-3f);
    EXPECT_NEAR(copied->RightEyeRotOffsetX, -4.0f, 1e-3f);
    EXPECT_NEAR(copied->RightEyeRotOffsetY, 1.5f, 1e-3f);
    EXPECT_EQ(copied->SaccadeSeed, 1337);
    EXPECT_NEAR(copied->BlinkRatePerMin, 22.0f, 1e-3f);
    EXPECT_FALSE(copied->EnableMicroSaccades);

    EXPECT_NEAR(copied->EmotionStrength, 0.82f, 1e-3f);
    EXPECT_NEAR(copied->EmotionContrast, 1.75f, 1e-3f);
    EXPECT_EQ(copied->MaxEmotions, 4);
    EXPECT_NEAR(copied->LiveBlendCoef, 0.45f, 1e-3f);
    EXPECT_NEAR(copied->LiveTransitionTime, 0.85f, 1e-3f);
    EXPECT_TRUE(copied->EnablePreferredEmotion);
    EXPECT_NEAR(copied->PreferredEmotionStrength, 0.65f, 1e-3f);
    EXPECT_NEAR(copied->EmotionAmazement, 0.11f, 1e-3f);
    EXPECT_NEAR(copied->EmotionAnger, 0.22f, 1e-3f);
    EXPECT_NEAR(copied->EmotionCheekiness, 0.33f, 1e-3f);
    EXPECT_NEAR(copied->EmotionDisgust, 0.14f, 1e-3f);
    EXPECT_NEAR(copied->EmotionFear, 0.15f, 1e-3f);
    EXPECT_NEAR(copied->EmotionGrief, 0.16f, 1e-3f);
    EXPECT_NEAR(copied->EmotionJoy, 0.80f, 1e-3f);
    EXPECT_NEAR(copied->EmotionOutOfBreath, 0.18f, 1e-3f);
    EXPECT_NEAR(copied->EmotionPain, 0.19f, 1e-3f);
    EXPECT_NEAR(copied->EmotionSadness, 0.21f, 1e-3f);

    EXPECT_NEAR(copied->Gain, 4.1f, 1e-3f);
    EXPECT_NEAR(copied->RegularizationL1, 0.12f, 1e-3f);
    EXPECT_NEAR(copied->RegularizationL2, 0.21f, 1e-3f);
    EXPECT_NEAR(copied->SymmetryCoupling, 0.77f, 1e-3f);
    EXPECT_NEAR(copied->TemporalSmoothing, 0.31f, 1e-3f);
    EXPECT_NEAR(copied->TemplateBBSize, 62.5f, 1e-3f);
    EXPECT_NEAR(copied->StrengthLiveliness, 1.35f, 1e-3f);
    EXPECT_NEAR(copied->AttackSmoothing, 0.18f, 1e-3f);
    EXPECT_NEAR(copied->ReleaseSmoothing, 0.64f, 1e-3f);

    // Legacy 6-axis schema aliases still deserialize cleanly.
    const ECS::EntityHandle legacy = world.CreateEntity();
    EXPECT_TRUE(schema->ApplyProperty(world, legacy, rCtx, "emotionBlend", "0.55", &err));
    EXPECT_TRUE(schema->ApplyProperty(world, legacy, rCtx, "emotionSurprise", "0.42", &err));
    EXPECT_TRUE(schema->ApplyProperty(world, legacy, rCtx, "emotionNeutral", "0.5", &err));
    const auto* legacyComp = world.GetComponent<Components::Audio2Face>(legacy);
    ASSERT_NE(legacyComp, nullptr);
    EXPECT_NEAR(legacyComp->EmotionStrength, 0.55f, 1e-3f);
    EXPECT_NEAR(legacyComp->EmotionAmazement, 0.42f, 1e-3f);

    Audio2FaceSystem::ReleaseEntity(world.GetWorldId(), entity);
}
