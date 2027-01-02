#include "Audio2FaceFormantSolver.h"

#include "Animation/Facial/FacialChannel.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>

namespace GameEngine::Audio2Face
{
namespace
{

using Animation::FacialChannel;
using Animation::FacialPose;

constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;

constexpr std::array<std::pair<FacialChannel, FacialChannel>, 17> kSymmetricPairs = {{
    {FacialChannel::EyeBlinkLeft, FacialChannel::EyeBlinkRight},
    {FacialChannel::EyeSquintLeft, FacialChannel::EyeSquintRight},
    {FacialChannel::EyeWideLeft, FacialChannel::EyeWideRight},
    {FacialChannel::MouthSmileLeft, FacialChannel::MouthSmileRight},
    {FacialChannel::MouthFrownLeft, FacialChannel::MouthFrownRight},
    {FacialChannel::MouthDimpleLeft, FacialChannel::MouthDimpleRight},
    {FacialChannel::MouthStretchLeft, FacialChannel::MouthStretchRight},
    {FacialChannel::MouthPressLeft, FacialChannel::MouthPressRight},
    {FacialChannel::MouthLowerDownLeft, FacialChannel::MouthLowerDownRight},
    {FacialChannel::MouthUpperUpLeft, FacialChannel::MouthUpperUpRight},
    {FacialChannel::BrowDownLeft, FacialChannel::BrowDownRight},
    {FacialChannel::BrowOuterUpLeft, FacialChannel::BrowOuterUpRight},
    {FacialChannel::CheekSquintLeft, FacialChannel::CheekSquintRight},
    {FacialChannel::NoseSneerLeft, FacialChannel::NoseSneerRight},
    {FacialChannel::EyeLookUpLeft, FacialChannel::EyeLookUpRight},
    {FacialChannel::EyeLookDownLeft, FacialChannel::EyeLookDownRight},
    {FacialChannel::EyeLookInLeft, FacialChannel::EyeLookOutRight},
}};

float ClampUnit(float v)
{
    if (!std::isfinite(v)) return 0.0f;
    return std::clamp(v, 0.0f, 1.0f);
}

void AddChannel(FacialPose& pose, FacialChannel ch, float delta)
{
    pose.SetWeight(ch, pose.GetWeight(ch) + delta);
}

float GoertzelPower(std::span<const float> mono, uint32 sampleRateHz, float freqHz)
{
    if (mono.empty() || sampleRateHz == 0u || freqHz <= 0.0f || freqHz >= 0.5f * static_cast<float>(sampleRateHz))
        return 0.0f;

    const float omega = kTwoPi * freqHz / static_cast<float>(sampleRateHz);
    const float coeff = 2.0f * std::cos(omega);
    float sPrev = 0.0f;
    float sPrev2 = 0.0f;
    for (float sample : mono)
    {
        const float finite = std::isfinite(sample) ? std::clamp(sample, -1.0f, 1.0f) : 0.0f;
        const float s = finite + coeff * sPrev - sPrev2;
        sPrev2 = sPrev;
        sPrev = s;
    }
    const float power = sPrev2 * sPrev2 + sPrev * sPrev - coeff * sPrev * sPrev2;
    const float norm = static_cast<float>(mono.size());
    return (norm > 0.0f) ? std::sqrt(std::max(0.0f, power)) / norm : 0.0f;
}

} // namespace

void Audio2EmotionWeights::Sanitize()
{
    Neutral = ClampUnit(Neutral);
    Joy = ClampUnit(Joy);
    Anger = ClampUnit(Anger);
    Sadness = ClampUnit(Sadness);
    Fear = ClampUnit(Fear);
    Surprise = ClampUnit(Surprise);
}

void Audio2EmotionWeights::Normalize()
{
    Sanitize();
    const float sum = Neutral + Joy + Anger + Sadness + Fear + Surprise;
    if (sum <= 1e-5f)
    {
        Neutral = 1.0f;
        return;
    }
    const float inv = 1.0f / sum;
    Neutral *= inv;
    Joy *= inv;
    Anger *= inv;
    Sadness *= inv;
    Fear *= inv;
    Surprise *= inv;
}

AudioSpectralFeatures AnalyzeAudioFormants(const AudioPcmFrame& frame)
{
    AudioSpectralFeatures f;
    if (frame.Samples.empty() || frame.SampleRateHz == 0u || frame.ChannelCount == 0u)
        return f;

    const size_t step = frame.ChannelCount;
    const size_t frameCount = frame.Samples.size() / step;
    if (frameCount == 0u)
        return f;

    // Extract mono span buffer limited to 1024 samples for predictable real-time cost.
    const size_t maxSamples = std::min<size_t>(frameCount, 1024u);
    std::array<float, 1024> mono{};
    double sumSq = 0.0;
    size_t zeroCrossings = 0u;
    float prevSample = 0.0f;
    for (size_t i = 0u; i < maxSamples; ++i)
    {
        float val = 0.0f;
        for (uint32 ch = 0u; ch < frame.ChannelCount; ++ch)
        {
            const float raw = frame.Samples[i * step + ch];
            if (std::isfinite(raw))
                val += std::clamp(raw, -1.0f, 1.0f);
        }
        val /= static_cast<float>(frame.ChannelCount);
        mono[i] = val;
        sumSq += static_cast<double>(val) * static_cast<double>(val);
        if (i > 0u && ((val >= 0.0f) != (prevSample >= 0.0f)))
            ++zeroCrossings;
        prevSample = val;
    }

    const std::span<const float> monoSpan(mono.data(), maxSamples);
    f.RmsEnergy = static_cast<float>(std::sqrt(sumSq / static_cast<double>(maxSamples)));
    f.ZeroCrossingRate = (maxSamples > 1u)
        ? static_cast<float>(zeroCrossings) / static_cast<float>(maxSamples - 1u)
        : 0.0f;

    // Goertzel DFT energy probes spanning F1 (low), F2 (mid), and F3/sibilant (high) regions.
    f.LowBandEnergy = (GoertzelPower(monoSpan, frame.SampleRateHz, 320.0f) +
                       GoertzelPower(monoSpan, frame.SampleRateHz, 500.0f) +
                       GoertzelPower(monoSpan, frame.SampleRateHz, 700.0f)) / 3.0f;
    f.MidBandEnergy = (GoertzelPower(monoSpan, frame.SampleRateHz, 1050.0f) +
                       GoertzelPower(monoSpan, frame.SampleRateHz, 1550.0f) +
                       GoertzelPower(monoSpan, frame.SampleRateHz, 2250.0f)) / 3.0f;
    f.HighBandEnergy = (GoertzelPower(monoSpan, frame.SampleRateHz, 3300.0f) +
                        GoertzelPower(monoSpan, frame.SampleRateHz, 4400.0f) +
                        GoertzelPower(monoSpan, frame.SampleRateHz, 5800.0f)) / 3.0f;

    const float totalBand = f.LowBandEnergy + f.MidBandEnergy + f.HighBandEnergy + 1e-5f;
    const float lowRatio = f.LowBandEnergy / totalBand;
    const float midRatio = f.MidBandEnergy / totalBand;
    const float highRatio = f.HighBandEnergy / totalBand;

    f.FricativeScore = std::clamp(highRatio * 1.4f + f.ZeroCrossingRate * 0.9f - lowRatio * 0.5f, 0.0f, 1.0f);
    f.VoicingScore = std::clamp((1.0f - f.FricativeScore) * (f.RmsEnergy > 0.015f ? 1.0f : 0.0f), 0.0f, 1.0f);
    f.OpennessScore = std::clamp(lowRatio * 1.6f * (1.0f - f.FricativeScore * 0.7f), 0.0f, 1.0f);
    f.RoundingScore = std::clamp(lowRatio * 1.25f * (1.0f - midRatio * 0.9f) * (1.0f - f.FricativeScore), 0.0f, 1.0f);
    f.SpreadScore = std::clamp(midRatio * 1.85f * (1.0f - f.FricativeScore * 0.65f), 0.0f, 1.0f);
    return f;
}

void MapFormantsToVisemes(const AudioSpectralFeatures& features, float gain, FacialPose& outPose)
{
    outPose.Reset();
    const float safeGain = (std::isfinite(gain) && gain > 0.0f) ? gain : 3.0f;
    const float activity = std::clamp(features.RmsEnergy * safeGain, 0.0f, 1.0f);
    if (activity < 0.02f)
        return;

    const float openW = activity * features.OpennessScore;
    const float roundW = activity * features.RoundingScore;
    const float spreadW = activity * features.SpreadScore;
    const float fricW = activity * features.FricativeScore;

    // Jaw & lip openness (/a/ vowel dominant)
    AddChannel(outPose, FacialChannel::JawOpen, openW * 0.95f + spreadW * 0.25f + roundW * 0.30f);
    AddChannel(outPose, FacialChannel::MouthLowerDownLeft, openW * 0.55f);
    AddChannel(outPose, FacialChannel::MouthLowerDownRight, openW * 0.55f);

    // Lip rounding (/o/, /u/ vowels)
    AddChannel(outPose, FacialChannel::MouthFunnel, roundW * 0.85f + openW * 0.15f);
    AddChannel(outPose, FacialChannel::MouthPucker, roundW * 0.68f);

    // Lip spread (/i/, /e/ vowels)
    AddChannel(outPose, FacialChannel::MouthStretchLeft, spreadW * 0.72f);
    AddChannel(outPose, FacialChannel::MouthStretchRight, spreadW * 0.72f);
    AddChannel(outPose, FacialChannel::MouthDimpleLeft, spreadW * 0.25f);
    AddChannel(outPose, FacialChannel::MouthDimpleRight, spreadW * 0.25f);
    AddChannel(outPose, FacialChannel::MouthUpperUpLeft, spreadW * 0.22f + fricW * 0.55f);
    AddChannel(outPose, FacialChannel::MouthUpperUpRight, spreadW * 0.22f + fricW * 0.55f);

    // Fricative / sibilant (/s/, /f/) articulation
    AddChannel(outPose, FacialChannel::MouthClose, fricW * 0.62f);
    AddChannel(outPose, FacialChannel::MouthRollLower, fricW * 0.45f);
    AddChannel(outPose, FacialChannel::MouthPressLeft, fricW * 0.35f);
    AddChannel(outPose, FacialChannel::MouthPressRight, fricW * 0.35f);
    AddChannel(outPose, FacialChannel::MouthShrugUpper, fricW * 0.28f);

    // Gentle brow speech prosody coupled to vocal loudness
    AddChannel(outPose, FacialChannel::BrowInnerUp, activity * 0.14f);
    outPose.Clamp();
}

void ApplyEmotionModulation(const Audio2EmotionWeights& rawEmotion,
                            float blendStrength,
                            FacialPose& inOutPose)
{
    Audio2EmotionWeights e = rawEmotion;
    e.Sanitize();
    const float k = ClampUnit(blendStrength);
    if (k <= 1e-4f)
        return;

    if (e.Joy > 1e-4f)
    {
        const float w = e.Joy * k;
        AddChannel(inOutPose, FacialChannel::MouthSmileLeft, 0.75f * w);
        AddChannel(inOutPose, FacialChannel::MouthSmileRight, 0.75f * w);
        AddChannel(inOutPose, FacialChannel::CheekSquintLeft, 0.48f * w);
        AddChannel(inOutPose, FacialChannel::CheekSquintRight, 0.48f * w);
        AddChannel(inOutPose, FacialChannel::EyeSquintLeft, 0.28f * w);
        AddChannel(inOutPose, FacialChannel::EyeSquintRight, 0.28f * w);
    }
    if (e.Anger > 1e-4f)
    {
        const float w = e.Anger * k;
        AddChannel(inOutPose, FacialChannel::BrowDownLeft, 0.80f * w);
        AddChannel(inOutPose, FacialChannel::BrowDownRight, 0.80f * w);
        AddChannel(inOutPose, FacialChannel::NoseSneerLeft, 0.48f * w);
        AddChannel(inOutPose, FacialChannel::NoseSneerRight, 0.48f * w);
        AddChannel(inOutPose, FacialChannel::MouthFrownLeft, 0.42f * w);
        AddChannel(inOutPose, FacialChannel::MouthFrownRight, 0.42f * w);
        AddChannel(inOutPose, FacialChannel::JawForward, 0.30f * w);
    }
    if (e.Sadness > 1e-4f)
    {
        const float w = e.Sadness * k;
        AddChannel(inOutPose, FacialChannel::BrowInnerUp, 0.70f * w);
        AddChannel(inOutPose, FacialChannel::MouthFrownLeft, 0.65f * w);
        AddChannel(inOutPose, FacialChannel::MouthFrownRight, 0.65f * w);
        AddChannel(inOutPose, FacialChannel::MouthShrugLower, 0.35f * w);
    }
    if (e.Fear > 1e-4f)
    {
        const float w = e.Fear * k;
        AddChannel(inOutPose, FacialChannel::EyeWideLeft, 0.70f * w);
        AddChannel(inOutPose, FacialChannel::EyeWideRight, 0.70f * w);
        AddChannel(inOutPose, FacialChannel::BrowInnerUp, 0.60f * w);
        AddChannel(inOutPose, FacialChannel::MouthStretchLeft, 0.45f * w);
        AddChannel(inOutPose, FacialChannel::MouthStretchRight, 0.45f * w);
        AddChannel(inOutPose, FacialChannel::JawOpen, 0.18f * w);
    }
    if (e.Surprise > 1e-4f)
    {
        const float w = e.Surprise * k;
        AddChannel(inOutPose, FacialChannel::BrowInnerUp, 0.68f * w);
        AddChannel(inOutPose, FacialChannel::BrowOuterUpLeft, 0.72f * w);
        AddChannel(inOutPose, FacialChannel::BrowOuterUpRight, 0.72f * w);
        AddChannel(inOutPose, FacialChannel::EyeWideLeft, 0.65f * w);
        AddChannel(inOutPose, FacialChannel::EyeWideRight, 0.65f * w);
        AddChannel(inOutPose, FacialChannel::JawOpen, 0.32f * w);
    }

    inOutPose.Clamp();
}

void ApplyBlinksAndMicroSaccades(float timeSeconds,
                                 float blinkRatePerMin,
                                 bool enableMicroSaccades,
                                 FacialPose& inOutPose)
{
    const float t = std::isfinite(timeSeconds) ? std::max(0.0f, timeSeconds) : 0.0f;
    if (blinkRatePerMin > 0.1f)
    {
        const float period = 60.0f / std::clamp(blinkRatePerMin, 2.0f, 60.0f);
        const float phase = std::fmod(t, period);
        constexpr float kBlinkCloseDur = 0.08f;
        constexpr float kBlinkOpenDur = 0.14f;
        float blink = 0.0f;
        if (phase < kBlinkCloseDur)
        {
            blink = phase / kBlinkCloseDur;
        }
        else if (phase < kBlinkCloseDur + kBlinkOpenDur)
        {
            blink = 1.0f - (phase - kBlinkCloseDur) / kBlinkOpenDur;
        }
        blink = std::clamp(blink, 0.0f, 1.0f);
        inOutPose.SetWeight(FacialChannel::EyeBlinkLeft, std::max(inOutPose.GetWeight(FacialChannel::EyeBlinkLeft), blink));
        inOutPose.SetWeight(FacialChannel::EyeBlinkRight, std::max(inOutPose.GetWeight(FacialChannel::EyeBlinkRight), blink));
    }

    if (enableMicroSaccades)
    {
        const float yaw = 0.08f * std::sin(t * 1.13f) + 0.04f * std::sin(t * 3.7f);
        const float pitch = 0.06f * std::sin(t * 0.89f + 0.7f);
        if (yaw > 0.0f)
        {
            AddChannel(inOutPose, FacialChannel::EyeLookOutRight, yaw);
            AddChannel(inOutPose, FacialChannel::EyeLookInLeft, yaw);
        }
        else
        {
            AddChannel(inOutPose, FacialChannel::EyeLookInRight, -yaw);
            AddChannel(inOutPose, FacialChannel::EyeLookOutLeft, -yaw);
        }
        if (pitch > 0.0f)
        {
            AddChannel(inOutPose, FacialChannel::EyeLookUpLeft, pitch);
            AddChannel(inOutPose, FacialChannel::EyeLookUpRight, pitch);
        }
        else
        {
            AddChannel(inOutPose, FacialChannel::EyeLookDownLeft, -pitch);
            AddChannel(inOutPose, FacialChannel::EyeLookDownRight, -pitch);
        }
    }

    inOutPose.Clamp();
}

void SolveBlendshapesPgd(const FacialPose& target,
                         const FacialPose& previous,
                         const Audio2FaceSolverConfig& config,
                         FacialPose& outSolved)
{
    const float regL2 = std::clamp(std::isfinite(config.RegularizationL2) ? config.RegularizationL2 : 0.08f, 0.0f, 0.9f);
    const float sym = std::clamp(std::isfinite(config.SymmetryCoupling) ? config.SymmetryCoupling : 0.65f, 0.0f, 1.0f);
    const float attackAlpha = std::clamp(std::isfinite(config.AttackSmoothing) ? config.AttackSmoothing : 0.25f, 0.0f, 0.98f);
    const float releaseAlpha = std::clamp(std::isfinite(config.ReleaseSmoothing) ? config.ReleaseSmoothing : 0.55f, 0.0f, 0.98f);
    const uint32 iters = std::clamp(config.PgdIterations, 1u, 16u);

    std::array<float, FacialPose::kChannelCount> x{};
    for (size_t i = 0u; i < FacialPose::kChannelCount; ++i)
        x[i] = ClampUnit(previous.Weights[i]);

    constexpr float kStep = 0.45f;
    for (uint32 iter = 0u; iter < iters; ++iter)
    {
        for (size_t i = 0u; i < FacialPose::kChannelCount; ++i)
        {
            const float tgt = ClampUnit(target.Weights[i]);
            // Gradient of 0.5 * ||x - target||^2 + 0.5 * regL2 * ||x||^2
            const float grad = (x[i] - tgt) + regL2 * x[i];
            x[i] = std::clamp(x[i] - kStep * grad, 0.0f, 1.0f);
        }

        if (sym > 1e-4f)
        {
            const float blend = sym * 0.25f;
            for (const auto& [leftCh, rightCh] : kSymmetricPairs)
            {
                const size_t li = static_cast<size_t>(leftCh);
                const size_t ri = static_cast<size_t>(rightCh);
                const float avg = 0.5f * (x[li] + x[ri]);
                x[li] = std::clamp(Math::Lerp(x[li], avg, blend), 0.0f, 1.0f);
                x[ri] = std::clamp(Math::Lerp(x[ri], avg, blend), 0.0f, 1.0f);
            }
        }
    }

    // Asymmetric attack/release temporal smoothing with strict [0, 1] box projection.
    for (size_t i = 0u; i < FacialPose::kChannelCount; ++i)
    {
        const float prev = ClampUnit(previous.Weights[i]);
        const float smooth = (x[i] >= prev) ? attackAlpha : releaseAlpha;
        outSolved.Weights[i] = std::clamp(Math::Lerp(x[i], prev, smooth), 0.0f, 1.0f);
    }
    outSolved.Clamp();
}

bool FormantAudio2FaceProvider::Evaluate(const AudioPcmFrame& frame, FacialPose& outPose)
{
    outPose.Reset();
    if (frame.Samples.empty() || frame.ChannelCount == 0u || frame.SampleRateHz == 0u)
    {
        outPose = m_PreviousPose;
        return false;
    }

    m_LastFeatures = AnalyzeAudioFormants(frame);
    FacialPose rawVisemes;
    MapFormantsToVisemes(m_LastFeatures, m_Config.Gain, rawVisemes);
    ApplyEmotionModulation(m_Emotion, m_Config.EmotionBlend, rawVisemes);
    ApplyBlinksAndMicroSaccades(m_TimeSeconds, m_Config.BlinkRatePerMin, m_Config.EnableMicroSaccades, rawVisemes);
    SolveBlendshapesPgd(rawVisemes, m_PreviousPose, m_Config, outPose);
    m_PreviousPose = outPose;
    return true;
}

void FormantAudio2FaceProvider::Reset()
{
    m_LastFeatures = AudioSpectralFeatures{};
    m_PreviousPose.Reset();
    m_TimeSeconds = 0.0f;
}

} // namespace GameEngine::Audio2Face
