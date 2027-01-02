#include "Audio2FaceFormantSolver.h"

#include "Audio2FaceWavLoader.h"

#include "Animation/Facial/FacialChannel.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <numeric>
#include <utility>

namespace GameEngine::Audio2Face
{
namespace
{

using Animation::FacialChannel;
using Animation::FacialPose;

constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;
constexpr float kDefaultTemplateBBSize = 54.7f;
constexpr float kMaxEyeAngleDeg = 25.0f;
constexpr float kSyntheticCycleSeconds = 4.0f;

constexpr std::array<const char*, kEmotionChannelCount> kEmotionNames = {{
    "amazement",
    "anger",
    "cheekiness",
    "disgust",
    "fear",
    "grief",
    "joy",
    "outOfBreath",
    "pain",
    "sadness",
}};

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

float ClampFiniteUnit(float v)
{
    if (!std::isfinite(v))
        return 0.0f;
    return Math::Clamp01(v);
}

float ClampFinite(float v, float lo, float hi, float fallback)
{
    if (!std::isfinite(v))
        return fallback;
    return std::clamp(v, lo, hi);
}

void AddChannel(FacialPose& pose, FacialChannel ch, float delta)
{
    pose.SetWeight(ch, pose.GetWeight(ch) + delta);
}

bool IsEyeLookChannel(FacialChannel ch)
{
    switch (ch)
    {
    case FacialChannel::EyeLookDownLeft:
    case FacialChannel::EyeLookInLeft:
    case FacialChannel::EyeLookOutLeft:
    case FacialChannel::EyeLookUpLeft:
    case FacialChannel::EyeLookDownRight:
    case FacialChannel::EyeLookInRight:
    case FacialChannel::EyeLookOutRight:
    case FacialChannel::EyeLookUpRight:
        return true;
    default:
        return false;
    }
}

/// Normalized anatomical vertical coordinate in [0, 1] used to split upper vs lower face
/// via FaceMaskLevel and FaceMaskSoftness.
float ChannelVerticalCoordinate(FacialChannel ch)
{
    switch (ch)
    {
    case FacialChannel::JawForward:
    case FacialChannel::JawLeft:
    case FacialChannel::JawRight:
    case FacialChannel::JawOpen:
        return 0.18f;

    case FacialChannel::MouthLowerDownLeft:
    case FacialChannel::MouthLowerDownRight:
    case FacialChannel::MouthRollLower:
    case FacialChannel::MouthShrugLower:
    case FacialChannel::MouthFrownLeft:
    case FacialChannel::MouthFrownRight:
    case FacialChannel::TongueOut:
        return 0.28f;

    case FacialChannel::MouthClose:
    case FacialChannel::MouthFunnel:
    case FacialChannel::MouthPucker:
    case FacialChannel::MouthLeft:
    case FacialChannel::MouthRight:
    case FacialChannel::MouthPressLeft:
    case FacialChannel::MouthPressRight:
    case FacialChannel::MouthStretchLeft:
    case FacialChannel::MouthStretchRight:
    case FacialChannel::MouthDimpleLeft:
    case FacialChannel::MouthDimpleRight:
    case FacialChannel::MouthSmileLeft:
    case FacialChannel::MouthSmileRight:
        return 0.38f;

    case FacialChannel::MouthUpperUpLeft:
    case FacialChannel::MouthUpperUpRight:
    case FacialChannel::MouthRollUpper:
    case FacialChannel::MouthShrugUpper:
        return 0.46f;

    case FacialChannel::CheekPuff:
    case FacialChannel::CheekSquintLeft:
    case FacialChannel::CheekSquintRight:
    case FacialChannel::NoseSneerLeft:
    case FacialChannel::NoseSneerRight:
        return 0.58f;

    case FacialChannel::EyeBlinkLeft:
    case FacialChannel::EyeBlinkRight:
    case FacialChannel::EyeSquintLeft:
    case FacialChannel::EyeSquintRight:
    case FacialChannel::EyeWideLeft:
    case FacialChannel::EyeWideRight:
    case FacialChannel::EyeLookDownLeft:
    case FacialChannel::EyeLookInLeft:
    case FacialChannel::EyeLookOutLeft:
    case FacialChannel::EyeLookUpLeft:
    case FacialChannel::EyeLookDownRight:
    case FacialChannel::EyeLookInRight:
    case FacialChannel::EyeLookOutRight:
    case FacialChannel::EyeLookUpRight:
        return 0.78f;

    case FacialChannel::BrowDownLeft:
    case FacialChannel::BrowDownRight:
    case FacialChannel::BrowInnerUp:
    case FacialChannel::BrowOuterUpLeft:
    case FacialChannel::BrowOuterUpRight:
        return 0.92f;

    default:
        return 0.5f;
    }
}

float HashSaccadeSigned(uint32 seed)
{
    seed ^= seed << 13u;
    seed ^= seed >> 17u;
    seed ^= seed << 5u;
    return (static_cast<float>(seed & 0xFFFFu) / 32767.5f) - 1.0f;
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

const char* EmotionChannelToString(Audio2EmotionChannel channel)
{
    const size_t idx = static_cast<size_t>(channel);
    if (idx >= kEmotionNames.size())
        return "";
    return kEmotionNames[idx];
}

std::array<float, kEmotionChannelCount> Audio2EmotionWeights::ToArray() const
{
    return {
        Amazement,
        Anger,
        Cheekiness,
        Disgust,
        Fear,
        Grief,
        Joy,
        OutOfBreath,
        Pain,
        Sadness,
    };
}

Audio2EmotionWeights Audio2EmotionWeights::FromArray(const std::array<float, kEmotionChannelCount>& values)
{
    Audio2EmotionWeights w;
    w.Amazement = values[0];
    w.Anger = values[1];
    w.Cheekiness = values[2];
    w.Disgust = values[3];
    w.Fear = values[4];
    w.Grief = values[5];
    w.Joy = values[6];
    w.OutOfBreath = values[7];
    w.Pain = values[8];
    w.Sadness = values[9];
    return w;
}

void Audio2EmotionWeights::Sanitize()
{
    Amazement = ClampFiniteUnit(Amazement);
    Anger = ClampFiniteUnit(Anger);
    Cheekiness = ClampFiniteUnit(Cheekiness);
    Disgust = ClampFiniteUnit(Disgust);
    Fear = ClampFiniteUnit(Fear);
    Grief = ClampFiniteUnit(Grief);
    Joy = ClampFiniteUnit(Joy);
    OutOfBreath = ClampFiniteUnit(OutOfBreath);
    Pain = ClampFiniteUnit(Pain);
    Sadness = ClampFiniteUnit(Sadness);
}

void Audio2EmotionWeights::Normalize()
{
    Sanitize();
    auto arr = ToArray();
    float sum = 0.0f;
    for (float v : arr)
        sum += v;
    if (sum <= 1e-5f)
        return;
    const float inv = 1.0f / sum;
    for (float& v : arr)
        v *= inv;
    *this = FromArray(arr);
}

void EmotionPostProcessor::Reset()
{
    m_PrevEmotion.fill(0.0f);
    m_PrevBlended.fill(0.0f);
    m_FirstFrame = true;
}

Audio2EmotionWeights EmotionPostProcessor::Process(const Audio2EmotionWeights& inputEmotions,
                                                   const Audio2EmotionWeights& preferredEmotions,
                                                   const EmotionPostProcessParams& params,
                                                   float dtSeconds)
{
    Audio2EmotionWeights cleanIn = inputEmotions;
    cleanIn.Sanitize();
    Audio2EmotionWeights cleanPref = preferredEmotions;
    cleanPref.Sanitize();

    std::array<float, kEmotionChannelCount> cur = cleanIn.ToArray();
    const std::array<float, kEmotionChannelCount> pref = cleanPref.ToArray();

    // 1. Contrast power curve preserving active sum while sharpening (> 1) or flattening (< 1).
    const float contrast = ClampFinite(params.EmotionContrast, 0.1f, 3.0f, 1.0f);
    if (std::fabs(contrast - 1.0f) > 1e-4f)
    {
        float origSum = 0.0f;
        float powSum = 0.0f;
        std::array<float, kEmotionChannelCount> powered{};
        for (size_t i = 0u; i < kEmotionChannelCount; ++i)
        {
            origSum += cur[i];
            if (cur[i] > 0.0f)
            {
                powered[i] = std::pow(cur[i], contrast);
                powSum += powered[i];
            }
        }
        if (origSum > 1e-6f && powSum > 1e-6f)
        {
            const float scale = origSum / powSum;
            for (size_t i = 0u; i < kEmotionChannelCount; ++i)
                cur[i] = Math::Clamp01(powered[i] * scale);
        }
    }

    // 2. Top-K MaxEmotions pruning (keep K strongest channels, zero the rest).
    const size_t maxKeep = static_cast<size_t>(std::clamp(params.MaxEmotions, 1, static_cast<int32>(kEmotionChannelCount)));
    if (maxKeep < kEmotionChannelCount)
    {
        std::array<size_t, kEmotionChannelCount> order{};
        std::iota(order.begin(), order.end(), 0u);
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
            return cur[a] > cur[b];
        });
        for (size_t rank = maxKeep; rank < kEmotionChannelCount; ++rank)
            cur[order[rank]] = 0.0f;
    }

    // 3. Live blend inertia against previous live emotion frame.
    const float liveBlend = ClampFinite(params.LiveBlendCoef, 0.0f, 1.0f, 0.7f);
    if (!m_FirstFrame)
    {
        for (size_t i = 0u; i < kEmotionChannelCount; ++i)
            cur[i] = Math::Lerp(cur[i], m_PrevEmotion[i], liveBlend);
    }
    m_PrevEmotion = cur;

    // 4. Preferred emotion blending.
    if (params.EnablePreferredEmotion)
    {
        const float prefStrength = ClampFinite(params.PreferredEmotionStrength, 0.0f, 1.0f, 0.5f);
        for (size_t i = 0u; i < kEmotionChannelCount; ++i)
            cur[i] = Math::Lerp(cur[i], pref[i], prefStrength);
    }

    // 5. Temporal transition smoothing across frames.
    const float dt = ClampFinite(dtSeconds, 0.0f, 1.0f, 1.0f / 30.0f);
    if (!m_FirstFrame)
    {
        const float transitionTime = std::max(ClampFinite(params.LiveTransitionTime, 1e-3f, 3.0f, 0.5f), 1e-3f);
        const float stepW = Math::Clamp01(dt / transitionTime);
        for (size_t i = 0u; i < kEmotionChannelCount; ++i)
            cur[i] = Math::Lerp(m_PrevBlended[i], cur[i], stepW);
    }
    m_PrevBlended = cur;

    // 6. Overall emotion strength multiplier.
    const float strength = ClampFinite(params.EmotionStrength, 0.0f, 1.0f, 0.6f);
    for (float& v : cur)
        v = Math::Clamp01(v * strength);

    m_FirstFrame = false;
    return Audio2EmotionWeights::FromArray(cur);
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

    f.FricativeScore = Math::Clamp01(highRatio * 1.4f + f.ZeroCrossingRate * 0.9f - lowRatio * 0.5f);
    f.VoicingScore = Math::Clamp01((1.0f - f.FricativeScore) * (f.RmsEnergy > 0.015f ? 1.0f : 0.0f));
    f.OpennessScore = Math::Clamp01(lowRatio * 1.6f * (1.0f - f.FricativeScore * 0.7f));
    f.RoundingScore = Math::Clamp01(lowRatio * 1.25f * (1.0f - midRatio * 0.9f) * (1.0f - f.FricativeScore));
    f.SpreadScore = Math::Clamp01(midRatio * 1.85f * (1.0f - f.FricativeScore * 0.65f));
    return f;
}

Audio2EmotionWeights InferAcousticEmotion(const AudioSpectralFeatures& features, float gain)
{
    Audio2EmotionWeights out{};
    out.Joy = 0.0f;
    const float safeGain = (std::isfinite(gain) && gain > 0.0f) ? gain : 3.0f;
    const float activity = Math::Clamp01(features.RmsEnergy * safeGain);
    if (activity < 0.02f)
        return out;

    out.Joy = Math::Clamp01(activity * features.SpreadScore * 0.65f);
    out.Amazement = Math::Clamp01(activity * features.OpennessScore * 0.45f);
    out.OutOfBreath = Math::Clamp01(activity * features.FricativeScore * 0.55f);
    out.Anger = Math::Clamp01(activity * features.HighBandEnergy * 1.8f);
    out.Sadness = Math::Clamp01((1.0f - activity) * features.VoicingScore * 0.35f);
    return out;
}

void MapFormantsToVisemes(const AudioSpectralFeatures& features, float gain, FacialPose& outPose)
{
    outPose.Reset();
    const float safeGain = (std::isfinite(gain) && gain > 0.0f) ? gain : 3.0f;
    const float activity = Math::Clamp01(features.RmsEnergy * safeGain);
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
    const float k = ClampFiniteUnit(blendStrength);
    if (k <= 1e-4f)
        return;

    if (e.Amazement > 1e-4f)
    {
        const float w = e.Amazement * k;
        AddChannel(inOutPose, FacialChannel::BrowInnerUp, 0.72f * w);
        AddChannel(inOutPose, FacialChannel::BrowOuterUpLeft, 0.78f * w);
        AddChannel(inOutPose, FacialChannel::BrowOuterUpRight, 0.78f * w);
        AddChannel(inOutPose, FacialChannel::EyeWideLeft, 0.75f * w);
        AddChannel(inOutPose, FacialChannel::EyeWideRight, 0.75f * w);
        AddChannel(inOutPose, FacialChannel::JawOpen, 0.36f * w);
        AddChannel(inOutPose, FacialChannel::MouthFunnel, 0.22f * w);
    }
    if (e.Anger > 1e-4f)
    {
        const float w = e.Anger * k;
        AddChannel(inOutPose, FacialChannel::BrowDownLeft, 0.85f * w);
        AddChannel(inOutPose, FacialChannel::BrowDownRight, 0.85f * w);
        AddChannel(inOutPose, FacialChannel::EyeSquintLeft, 0.38f * w);
        AddChannel(inOutPose, FacialChannel::EyeSquintRight, 0.38f * w);
        AddChannel(inOutPose, FacialChannel::NoseSneerLeft, 0.52f * w);
        AddChannel(inOutPose, FacialChannel::NoseSneerRight, 0.52f * w);
        AddChannel(inOutPose, FacialChannel::MouthFrownLeft, 0.45f * w);
        AddChannel(inOutPose, FacialChannel::MouthFrownRight, 0.45f * w);
        AddChannel(inOutPose, FacialChannel::MouthPressLeft, 0.35f * w);
        AddChannel(inOutPose, FacialChannel::MouthPressRight, 0.35f * w);
        AddChannel(inOutPose, FacialChannel::JawForward, 0.32f * w);
    }
    if (e.Cheekiness > 1e-4f)
    {
        const float w = e.Cheekiness * k;
        AddChannel(inOutPose, FacialChannel::MouthSmileRight, 0.72f * w);
        AddChannel(inOutPose, FacialChannel::MouthSmileLeft, 0.28f * w);
        AddChannel(inOutPose, FacialChannel::MouthDimpleRight, 0.55f * w);
        AddChannel(inOutPose, FacialChannel::MouthRight, 0.30f * w);
        AddChannel(inOutPose, FacialChannel::BrowOuterUpRight, 0.48f * w);
        AddChannel(inOutPose, FacialChannel::EyeSquintLeft, 0.32f * w);
        AddChannel(inOutPose, FacialChannel::CheekSquintRight, 0.42f * w);
    }
    if (e.Disgust > 1e-4f)
    {
        const float w = e.Disgust * k;
        AddChannel(inOutPose, FacialChannel::NoseSneerLeft, 0.85f * w);
        AddChannel(inOutPose, FacialChannel::NoseSneerRight, 0.85f * w);
        AddChannel(inOutPose, FacialChannel::MouthUpperUpLeft, 0.65f * w);
        AddChannel(inOutPose, FacialChannel::MouthUpperUpRight, 0.65f * w);
        AddChannel(inOutPose, FacialChannel::BrowDownLeft, 0.45f * w);
        AddChannel(inOutPose, FacialChannel::BrowDownRight, 0.45f * w);
        AddChannel(inOutPose, FacialChannel::EyeSquintLeft, 0.40f * w);
        AddChannel(inOutPose, FacialChannel::EyeSquintRight, 0.40f * w);
        AddChannel(inOutPose, FacialChannel::MouthFrownLeft, 0.38f * w);
        AddChannel(inOutPose, FacialChannel::MouthFrownRight, 0.38f * w);
        AddChannel(inOutPose, FacialChannel::MouthShrugUpper, 0.45f * w);
    }
    if (e.Fear > 1e-4f)
    {
        const float w = e.Fear * k;
        AddChannel(inOutPose, FacialChannel::EyeWideLeft, 0.78f * w);
        AddChannel(inOutPose, FacialChannel::EyeWideRight, 0.78f * w);
        AddChannel(inOutPose, FacialChannel::BrowInnerUp, 0.70f * w);
        AddChannel(inOutPose, FacialChannel::MouthStretchLeft, 0.58f * w);
        AddChannel(inOutPose, FacialChannel::MouthStretchRight, 0.58f * w);
        AddChannel(inOutPose, FacialChannel::MouthLowerDownLeft, 0.30f * w);
        AddChannel(inOutPose, FacialChannel::MouthLowerDownRight, 0.30f * w);
        AddChannel(inOutPose, FacialChannel::JawOpen, 0.22f * w);
    }
    if (e.Grief > 1e-4f)
    {
        const float w = e.Grief * k;
        AddChannel(inOutPose, FacialChannel::BrowInnerUp, 0.85f * w);
        AddChannel(inOutPose, FacialChannel::BrowDownLeft, 0.28f * w);
        AddChannel(inOutPose, FacialChannel::BrowDownRight, 0.28f * w);
        AddChannel(inOutPose, FacialChannel::EyeSquintLeft, 0.48f * w);
        AddChannel(inOutPose, FacialChannel::EyeSquintRight, 0.48f * w);
        AddChannel(inOutPose, FacialChannel::MouthFrownLeft, 0.78f * w);
        AddChannel(inOutPose, FacialChannel::MouthFrownRight, 0.78f * w);
        AddChannel(inOutPose, FacialChannel::MouthShrugLower, 0.52f * w);
        AddChannel(inOutPose, FacialChannel::MouthPressLeft, 0.25f * w);
        AddChannel(inOutPose, FacialChannel::MouthPressRight, 0.25f * w);
        AddChannel(inOutPose, FacialChannel::CheekSquintLeft, 0.25f * w);
        AddChannel(inOutPose, FacialChannel::CheekSquintRight, 0.25f * w);
    }
    if (e.Joy > 1e-4f)
    {
        const float w = e.Joy * k;
        AddChannel(inOutPose, FacialChannel::MouthSmileLeft, 0.80f * w);
        AddChannel(inOutPose, FacialChannel::MouthSmileRight, 0.80f * w);
        AddChannel(inOutPose, FacialChannel::CheekSquintLeft, 0.55f * w);
        AddChannel(inOutPose, FacialChannel::CheekSquintRight, 0.55f * w);
        AddChannel(inOutPose, FacialChannel::EyeSquintLeft, 0.32f * w);
        AddChannel(inOutPose, FacialChannel::EyeSquintRight, 0.32f * w);
        AddChannel(inOutPose, FacialChannel::MouthDimpleLeft, 0.30f * w);
        AddChannel(inOutPose, FacialChannel::MouthDimpleRight, 0.30f * w);
    }
    if (e.OutOfBreath > 1e-4f)
    {
        const float w = e.OutOfBreath * k;
        AddChannel(inOutPose, FacialChannel::JawOpen, 0.52f * w);
        AddChannel(inOutPose, FacialChannel::MouthFunnel, 0.38f * w);
        AddChannel(inOutPose, FacialChannel::MouthLowerDownLeft, 0.42f * w);
        AddChannel(inOutPose, FacialChannel::MouthLowerDownRight, 0.42f * w);
        AddChannel(inOutPose, FacialChannel::CheekPuff, 0.32f * w);
        AddChannel(inOutPose, FacialChannel::BrowInnerUp, 0.22f * w);
        AddChannel(inOutPose, FacialChannel::EyeWideLeft, 0.18f * w);
        AddChannel(inOutPose, FacialChannel::EyeWideRight, 0.18f * w);
        AddChannel(inOutPose, FacialChannel::TongueOut, 0.12f * w);
    }
    if (e.Pain > 1e-4f)
    {
        const float w = e.Pain * k;
        AddChannel(inOutPose, FacialChannel::EyeSquintLeft, 0.78f * w);
        AddChannel(inOutPose, FacialChannel::EyeSquintRight, 0.78f * w);
        AddChannel(inOutPose, FacialChannel::BrowDownLeft, 0.62f * w);
        AddChannel(inOutPose, FacialChannel::BrowDownRight, 0.62f * w);
        AddChannel(inOutPose, FacialChannel::BrowInnerUp, 0.48f * w);
        AddChannel(inOutPose, FacialChannel::NoseSneerLeft, 0.55f * w);
        AddChannel(inOutPose, FacialChannel::NoseSneerRight, 0.55f * w);
        AddChannel(inOutPose, FacialChannel::MouthStretchLeft, 0.52f * w);
        AddChannel(inOutPose, FacialChannel::MouthStretchRight, 0.52f * w);
        AddChannel(inOutPose, FacialChannel::MouthUpperUpLeft, 0.42f * w);
        AddChannel(inOutPose, FacialChannel::MouthUpperUpRight, 0.42f * w);
        AddChannel(inOutPose, FacialChannel::MouthLowerDownLeft, 0.40f * w);
        AddChannel(inOutPose, FacialChannel::MouthLowerDownRight, 0.40f * w);
        AddChannel(inOutPose, FacialChannel::JawOpen, 0.28f * w);
    }
    if (e.Sadness > 1e-4f)
    {
        const float w = e.Sadness * k;
        AddChannel(inOutPose, FacialChannel::BrowInnerUp, 0.72f * w);
        AddChannel(inOutPose, FacialChannel::MouthFrownLeft, 0.66f * w);
        AddChannel(inOutPose, FacialChannel::MouthFrownRight, 0.66f * w);
        AddChannel(inOutPose, FacialChannel::MouthShrugLower, 0.38f * w);
        AddChannel(inOutPose, FacialChannel::MouthRollLower, 0.22f * w);
    }

    inOutPose.Clamp();
}

void ApplyBlinksAndEyesPostProcess(float timeSeconds,
                                   const AnimatorEyesParams& params,
                                   FacialPose& inOutPose,
                                   AnimatorAuxOutputs* outAux)
{
    const float t = std::isfinite(timeSeconds) ? std::max(0.0f, timeSeconds) : 0.0f;
    const uint32 seed = static_cast<uint32>(std::clamp(params.SaccadeSeed, 0, 4999));

    if (params.BlinkRatePerMin > 0.1f)
    {
        const float period = 60.0f / ClampFinite(params.BlinkRatePerMin, 2.0f, 60.0f, 16.0f);
        const float phaseOffset = (static_cast<float>(seed % 100u) / 100.0f) * period;
        const float phase = Math::Wrap(t + phaseOffset, period);
        constexpr float kBlinkCloseDur = 0.08f;
        constexpr float kBlinkOpenDur = 0.14f;
        float blink = 0.0f;
        if (phase < kBlinkCloseDur)
            blink = phase / kBlinkCloseDur;
        else if (phase < kBlinkCloseDur + kBlinkOpenDur)
            blink = 1.0f - (phase - kBlinkCloseDur) / kBlinkOpenDur;
        blink = Math::Clamp01(blink);
        inOutPose.SetWeight(FacialChannel::EyeBlinkLeft,
                            std::max(inOutPose.GetWeight(FacialChannel::EyeBlinkLeft), blink));
        inOutPose.SetWeight(FacialChannel::EyeBlinkRight,
                            std::max(inOutPose.GetWeight(FacialChannel::EyeBlinkRight), blink));
    }

    const float eyeballsStrength = ClampFinite(params.EyeballsStrength, 0.0f, 2.0f, 1.0f);
    const float saccadeStrength = ClampFinite(params.SaccadeStrength, 0.0f, 2.0f, 0.6f);

    float saccadeYawDeg = 0.0f;
    float saccadePitchDeg = 0.0f;
    if (params.EnableMicroSaccades && saccadeStrength > 1e-4f)
    {
        // Deterministic fixation-and-jump saccade generator seeded by SaccadeSeed.
        constexpr float kFixationDuration = 0.65f;
        const float scaledT = t / kFixationDuration;
        const uint32 stepIdx = static_cast<uint32>(std::floor(scaledT));
        const float frac = scaledT - static_cast<float>(stepIdx);
        const float blend = Math::SmoothStep(0.0f, 0.16f, frac);

        const uint32 s0 = (stepIdx + seed * 31u + 17u) * 1664525u + 1013904223u;
        const uint32 s1 = (stepIdx + 1u + seed * 31u + 17u) * 1664525u + 1013904223u;

        const float yaw0 = HashSaccadeSigned(s0) * 6.5f;
        const float yaw1 = HashSaccadeSigned(s1) * 6.5f;
        const float pitch0 = HashSaccadeSigned(s0 ^ 0x9E3779B9u) * 4.2f;
        const float pitch1 = HashSaccadeSigned(s1 ^ 0x9E3779B9u) * 4.2f;

        const float microYaw = 1.1f * std::sin(t * 2.3f + static_cast<float>(seed) * 0.13f);
        const float microPitch = 0.75f * std::sin(t * 1.7f + 0.9f + static_cast<float>(seed) * 0.07f);

        saccadeYawDeg = (Math::Lerp(yaw0, yaw1, blend) + microYaw) * saccadeStrength;
        saccadePitchDeg = (Math::Lerp(pitch0, pitch1, blend) + microPitch) * saccadeStrength;
    }

    const float leftYawDeg =
        saccadeYawDeg * eyeballsStrength + ClampFinite(params.LeftEyeRotOffsetX, -10.0f, 10.0f, 0.0f);
    const float leftPitchDeg =
        saccadePitchDeg * eyeballsStrength + ClampFinite(params.LeftEyeRotOffsetY, -10.0f, 10.0f, 0.0f);
    const float rightYawDeg =
        saccadeYawDeg * eyeballsStrength + ClampFinite(params.RightEyeRotOffsetX, -10.0f, 10.0f, 0.0f);
    const float rightPitchDeg =
        saccadePitchDeg * eyeballsStrength + ClampFinite(params.RightEyeRotOffsetY, -10.0f, 10.0f, 0.0f);

    if (outAux)
    {
        outAux->LeftEyeYawDeg = leftYawDeg;
        outAux->LeftEyePitchDeg = leftPitchDeg;
        outAux->RightEyeYawDeg = rightYawDeg;
        outAux->RightEyePitchDeg = rightPitchDeg;
    }

    // Clear and write eye-look channels directly from per-eye yaw/pitch angles.
    const float leftYawNorm = std::clamp(leftYawDeg / kMaxEyeAngleDeg, -1.0f, 1.0f);
    const float leftPitchNorm = std::clamp(leftPitchDeg / kMaxEyeAngleDeg, -1.0f, 1.0f);
    const float rightYawNorm = std::clamp(rightYawDeg / kMaxEyeAngleDeg, -1.0f, 1.0f);
    const float rightPitchNorm = std::clamp(rightPitchDeg / kMaxEyeAngleDeg, -1.0f, 1.0f);

    inOutPose.SetWeight(FacialChannel::EyeLookInLeft, std::max(0.0f, leftYawNorm));
    inOutPose.SetWeight(FacialChannel::EyeLookOutLeft, std::max(0.0f, -leftYawNorm));
    inOutPose.SetWeight(FacialChannel::EyeLookUpLeft, std::max(0.0f, leftPitchNorm));
    inOutPose.SetWeight(FacialChannel::EyeLookDownLeft, std::max(0.0f, -leftPitchNorm));

    inOutPose.SetWeight(FacialChannel::EyeLookOutRight, std::max(0.0f, rightYawNorm));
    inOutPose.SetWeight(FacialChannel::EyeLookInRight, std::max(0.0f, -rightYawNorm));
    inOutPose.SetWeight(FacialChannel::EyeLookUpRight, std::max(0.0f, rightPitchNorm));
    inOutPose.SetWeight(FacialChannel::EyeLookDownRight, std::max(0.0f, -rightPitchNorm));

    inOutPose.Clamp();
}

void ApplyBlinksAndMicroSaccades(float timeSeconds,
                                 float blinkRatePerMin,
                                 bool enableMicroSaccades,
                                 FacialPose& inOutPose)
{
    AnimatorEyesParams params{};
    params.BlinkRatePerMin = blinkRatePerMin;
    params.EnableMicroSaccades = enableMicroSaccades;
    ApplyBlinksAndEyesPostProcess(timeSeconds, params, inOutPose, nullptr);
}

void ApplySkinPostProcess(const FacialPose& previousPose,
                          const AnimatorSkinParams& params,
                          float dtSeconds,
                          FacialPose& inOutPose)
{
    const float skinStrength = ClampFinite(params.SkinStrength, 0.0f, 2.0f, 1.0f);
    const float upperStrength = ClampFinite(params.UpperFaceStrength, 0.0f, 2.0f, 1.0f);
    const float lowerStrength = ClampFinite(params.LowerFaceStrength, 0.0f, 2.0f, 1.0f);
    const float upperTau = ClampFinite(params.UpperFaceSmoothing, 0.001f, 0.1f, 0.001f);
    const float lowerTau = ClampFinite(params.LowerFaceSmoothing, 0.001f, 0.1f, 0.0023f);
    const float maskLevel = ClampFinite(params.FaceMaskLevel, 0.0f, 1.0f, 0.6f);
    const float maskSoft = ClampFinite(params.FaceMaskSoftness, 0.001f, 0.5f, 0.0085f);
    const float blinkStrength = ClampFinite(params.BlinkStrength, 0.0f, 2.0f, 1.0f);
    const float blinkOffset = ClampFinite(params.BlinkOffset, 0.0f, 1.0f, 0.0f);
    const float eyelidOpenOffset = ClampFinite(params.EyelidOpenOffset, -1.0f, 1.0f, 0.0f);
    const float lipOpenOffset = ClampFinite(params.LipOpenOffset, -0.2f, 0.2f, 0.0f);

    const float safeDt = ClampFinite(dtSeconds, 1e-4f, 0.5f, 1.0f / 30.0f);
    const float upperPrevWeight = std::exp(-safeDt / upperTau);
    const float lowerPrevWeight = std::exp(-safeDt / lowerTau);

    for (size_t i = 0u; i < FacialPose::kChannelCount; ++i)
    {
        const auto ch = static_cast<FacialChannel>(i);
        // Eye-look and tongue channels belong to Eyes and Tongue animators, not Skin.
        if (IsEyeLookChannel(ch) || ch == FacialChannel::TongueOut)
            continue;

        const float y = ChannelVerticalCoordinate(ch);
        const float upperMask = Math::SmoothStep(maskLevel - maskSoft, maskLevel + maskSoft, y);
        const float prevWeight = Math::Lerp(lowerPrevWeight, upperPrevWeight, upperMask);

        const float curVal = ClampFiniteUnit(inOutPose.Weights[i]);
        const float prevVal = ClampFiniteUnit(previousPose.Weights[i]);
        float val = Math::Lerp(curVal, prevVal, prevWeight);

        if (ch == FacialChannel::EyeBlinkLeft || ch == FacialChannel::EyeBlinkRight)
        {
            val = Math::Clamp01(val * blinkStrength + blinkOffset - eyelidOpenOffset * 0.5f);
        }
        else
        {
            const float regionStrength = Math::Lerp(lowerStrength, upperStrength, upperMask);
            val = Math::Clamp01(val * skinStrength * regionStrength);
        }
        inOutPose.Weights[i] = val;
    }

    // EyelidOpenOffset also widens eyelids when positive and slightly squints when negative.
    if (eyelidOpenOffset > 1e-4f)
    {
        AddChannel(inOutPose, FacialChannel::EyeWideLeft, eyelidOpenOffset * 0.60f);
        AddChannel(inOutPose, FacialChannel::EyeWideRight, eyelidOpenOffset * 0.60f);
    }
    else if (eyelidOpenOffset < -1e-4f)
    {
        AddChannel(inOutPose, FacialChannel::EyeSquintLeft, -eyelidOpenOffset * 0.35f);
        AddChannel(inOutPose, FacialChannel::EyeSquintRight, -eyelidOpenOffset * 0.35f);
    }

    // LipOpenOffset opens or seals the lip aperture around rest posture.
    if (lipOpenOffset > 1e-4f)
    {
        AddChannel(inOutPose, FacialChannel::JawOpen, lipOpenOffset * 1.5f);
        AddChannel(inOutPose, FacialChannel::MouthLowerDownLeft, lipOpenOffset * 1.2f);
        AddChannel(inOutPose, FacialChannel::MouthLowerDownRight, lipOpenOffset * 1.2f);
        AddChannel(inOutPose, FacialChannel::MouthUpperUpLeft, lipOpenOffset * 0.8f);
        AddChannel(inOutPose, FacialChannel::MouthUpperUpRight, lipOpenOffset * 0.8f);
        inOutPose.SetWeight(FacialChannel::MouthClose,
                            std::max(0.0f, inOutPose.GetWeight(FacialChannel::MouthClose) - lipOpenOffset * 2.0f));
    }
    else if (lipOpenOffset < -1e-4f)
    {
        const float seal = -lipOpenOffset;
        inOutPose.SetWeight(FacialChannel::JawOpen,
                            std::max(0.0f, inOutPose.GetWeight(FacialChannel::JawOpen) - seal * 1.5f));
        inOutPose.SetWeight(FacialChannel::MouthLowerDownLeft,
                            std::max(0.0f, inOutPose.GetWeight(FacialChannel::MouthLowerDownLeft) - seal * 1.2f));
        inOutPose.SetWeight(FacialChannel::MouthLowerDownRight,
                            std::max(0.0f, inOutPose.GetWeight(FacialChannel::MouthLowerDownRight) - seal * 1.2f));
        AddChannel(inOutPose, FacialChannel::MouthClose, seal * 2.0f);
        AddChannel(inOutPose, FacialChannel::MouthPressLeft, seal * 1.0f);
        AddChannel(inOutPose, FacialChannel::MouthPressRight, seal * 1.0f);
    }

    inOutPose.Clamp();
}

void ApplyTongueAndTeethPostProcess(const AudioSpectralFeatures& features,
                                    float gain,
                                    const AnimatorTongueParams& tongue,
                                    const AnimatorTeethParams& teeth,
                                    FacialPose& inOutPose,
                                    AnimatorAuxOutputs* outAux)
{
    const float safeGain = (std::isfinite(gain) && gain > 0.0f) ? gain : 3.0f;
    const float activity = Math::Clamp01(features.RmsEnergy * safeGain);

    const float tongueStrength = ClampFinite(tongue.TongueStrength, 0.0f, 3.0f, 1.0f);
    const float tongueHeight = ClampFinite(tongue.TongueHeightOffset, -3.0f, 3.0f, 0.0f);
    const float tongueDepth = ClampFinite(tongue.TongueDepthOffset, -3.0f, 3.0f, 0.0f);

    const float speechTongue = activity * (features.OpennessScore * 0.24f + features.SpreadScore * 0.16f);
    const float baseTongue = std::max(inOutPose.GetWeight(FacialChannel::TongueOut), speechTongue);
    const float finalTongue =
        Math::Clamp01(baseTongue * tongueStrength + tongueDepth * 0.15f + tongueHeight * 0.05f);
    inOutPose.SetWeight(FacialChannel::TongueOut, finalTongue);

    const float teethStrength = ClampFinite(teeth.LowerTeethStrength, 0.0f, 2.0f, 1.0f);
    const float teethHeight = ClampFinite(teeth.LowerTeethHeightOffset, -3.0f, 3.0f, 0.0f);
    const float teethDepth = ClampFinite(teeth.LowerTeethDepthOffset, -3.0f, 3.0f, 0.0f);

    const float jawOpen = inOutPose.GetWeight(FacialChannel::JawOpen);
    const float jawFwd = inOutPose.GetWeight(FacialChannel::JawForward);

    if (std::fabs(teethDepth) > 1e-4f)
        AddChannel(inOutPose, FacialChannel::JawForward, teethDepth * 0.08f);
    if (std::fabs(teethHeight) > 1e-4f)
    {
        AddChannel(inOutPose, FacialChannel::MouthLowerDownLeft, -teethHeight * 0.05f);
        AddChannel(inOutPose, FacialChannel::MouthLowerDownRight, -teethHeight * 0.05f);
    }

    if (outAux)
    {
        outAux->TongueOffsetY = tongueHeight * 0.004f;
        outAux->TongueOffsetZ = tongueDepth * 0.005f;
        outAux->LowerTeethOffsetY = -jawOpen * 0.035f * teethStrength + teethHeight * 0.005f;
        outAux->LowerTeethOffsetZ = jawFwd * 0.015f * teethStrength + teethDepth * 0.005f;
    }

    inOutPose.Clamp();
}

void SolveBlendshapesPgd(const FacialPose& target,
                         const FacialPose& previous,
                         const Audio2FaceSolverConfig& config,
                         FacialPose& outSolved)
{
    const float templateBB = ClampFinite(config.TemplateBBSize, 1.0f, 200.0f, kDefaultTemplateBBSize);
    const float regScale = kDefaultTemplateBBSize / templateBB;
    const float regL1 = ClampFinite(config.RegularizationL1, 0.0f, 2.0f, 0.05f) * regScale;
    const float regL2 = ClampFinite(config.RegularizationL2, 0.0f, 2.0f, 0.08f) * regScale;
    const float regTemporal = ClampFinite(config.TemporalSmoothing, 0.0f, 2.0f, 0.15f) * regScale;
    const float sym = ClampFinite(config.SymmetryCoupling, 0.0f, 1.0f, 0.65f);
    const float liveliness = ClampFinite(config.StrengthLiveliness, 0.0f, 2.0f, 1.0f);
    const float attackAlpha = ClampFinite(config.AttackSmoothing, 0.0f, 0.98f, 0.25f);
    const float releaseAlpha = ClampFinite(config.ReleaseSmoothing, 0.0f, 0.98f, 0.55f);
    const uint32 iters = std::clamp(config.PgdIterations, 1u, 16u);

    std::array<float, FacialPose::kChannelCount> x{};
    for (size_t i = 0u; i < FacialPose::kChannelCount; ++i)
        x[i] = ClampFiniteUnit(previous.Weights[i]);

    const float step = 1.0f / (2.0f + regL2 + regTemporal);
    for (uint32 iter = 0u; iter < iters; ++iter)
    {
        for (size_t i = 0u; i < FacialPose::kChannelCount; ++i)
        {
            const float tgt = Math::Clamp01(ClampFiniteUnit(target.Weights[i]) * liveliness);
            const float prev = ClampFiniteUnit(previous.Weights[i]);
            // Gradient of 0.5*||x - tgt||^2 + 0.5*regL2*||x||^2 + 0.5*regTemporal*||x - prev||^2
            const float grad = (x[i] - tgt) + regL2 * x[i] + regTemporal * (x[i] - prev);
            // Proximal L1 sparsity soft-thresholding projected onto [0, 1].
            x[i] = Math::Clamp01(x[i] - step * grad - step * regL1);
        }

        if (sym > 1e-4f)
        {
            const float blend = sym * 0.25f;
            for (const auto& [leftCh, rightCh] : kSymmetricPairs)
            {
                const size_t li = static_cast<size_t>(leftCh);
                const size_t ri = static_cast<size_t>(rightCh);
                const float avg = 0.5f * (x[li] + x[ri]);
                x[li] = Math::Clamp01(Math::Lerp(x[li], avg, blend));
                x[ri] = Math::Clamp01(Math::Lerp(x[ri], avg, blend));
            }
        }
    }

    // Asymmetric attack/release temporal smoothing with strict [0, 1] box projection.
    for (size_t i = 0u; i < FacialPose::kChannelCount; ++i)
    {
        const float prev = ClampFiniteUnit(previous.Weights[i]);
        const float smooth = (x[i] >= prev) ? attackAlpha : releaseAlpha;
        outSolved.Weights[i] = Math::Clamp01(Math::Lerp(x[i], prev, smooth));
    }
    outSolved.Clamp();
}

Audio2FaceSolverConfig BuildSolverConfigFromComponent(const Components::Audio2Face& comp)
{
    Audio2FaceSolverConfig cfg{};
    cfg.Gain = comp.Gain;
    cfg.RegularizationL1 = comp.RegularizationL1;
    cfg.RegularizationL2 = comp.RegularizationL2;
    cfg.SymmetryCoupling = comp.SymmetryCoupling;
    cfg.TemporalSmoothing = comp.TemporalSmoothing;
    cfg.TemplateBBSize = comp.TemplateBBSize;
    cfg.StrengthLiveliness = comp.StrengthLiveliness;
    cfg.AttackSmoothing = comp.AttackSmoothing;
    cfg.ReleaseSmoothing = comp.ReleaseSmoothing;

    cfg.Skin.SkinStrength = comp.SkinStrength;
    cfg.Skin.UpperFaceStrength = comp.UpperFaceStrength;
    cfg.Skin.LowerFaceStrength = comp.LowerFaceStrength;
    cfg.Skin.UpperFaceSmoothing = comp.UpperFaceSmoothing;
    cfg.Skin.LowerFaceSmoothing = comp.LowerFaceSmoothing;
    cfg.Skin.FaceMaskLevel = comp.FaceMaskLevel;
    cfg.Skin.FaceMaskSoftness = comp.FaceMaskSoftness;
    cfg.Skin.BlinkStrength = comp.BlinkStrength;
    cfg.Skin.BlinkOffset = comp.BlinkOffset;
    cfg.Skin.EyelidOpenOffset = comp.EyelidOpenOffset;
    cfg.Skin.LipOpenOffset = comp.LipOpenOffset;

    cfg.Tongue.TongueStrength = comp.TongueStrength;
    cfg.Tongue.TongueHeightOffset = comp.TongueHeightOffset;
    cfg.Tongue.TongueDepthOffset = comp.TongueDepthOffset;

    cfg.Teeth.LowerTeethStrength = comp.LowerTeethStrength;
    cfg.Teeth.LowerTeethHeightOffset = comp.LowerTeethHeightOffset;
    cfg.Teeth.LowerTeethDepthOffset = comp.LowerTeethDepthOffset;

    cfg.Eyes.EyeballsStrength = comp.EyeballsStrength;
    cfg.Eyes.SaccadeStrength = comp.SaccadeStrength;
    cfg.Eyes.LeftEyeRotOffsetX = comp.LeftEyeRotOffsetX;
    cfg.Eyes.LeftEyeRotOffsetY = comp.LeftEyeRotOffsetY;
    cfg.Eyes.RightEyeRotOffsetX = comp.RightEyeRotOffsetX;
    cfg.Eyes.RightEyeRotOffsetY = comp.RightEyeRotOffsetY;
    cfg.Eyes.SaccadeSeed = comp.SaccadeSeed;
    cfg.Eyes.BlinkRatePerMin = comp.BlinkRatePerMin;
    cfg.Eyes.EnableMicroSaccades = comp.EnableMicroSaccades;

    cfg.EmotionPostProcess.EmotionStrength = comp.EmotionStrength;
    cfg.EmotionPostProcess.EmotionContrast = comp.EmotionContrast;
    cfg.EmotionPostProcess.MaxEmotions = comp.MaxEmotions;
    cfg.EmotionPostProcess.LiveBlendCoef = comp.LiveBlendCoef;
    cfg.EmotionPostProcess.LiveTransitionTime = comp.LiveTransitionTime;
    cfg.EmotionPostProcess.EnablePreferredEmotion = comp.EnablePreferredEmotion;
    cfg.EmotionPostProcess.PreferredEmotionStrength = comp.PreferredEmotionStrength;
    return cfg;
}

Audio2EmotionWeights BuildEmotionWeightsFromComponent(const Components::Audio2Face& comp)
{
    Audio2EmotionWeights emo{};
    emo.Amazement = comp.EmotionAmazement;
    emo.Anger = comp.EmotionAnger;
    emo.Cheekiness = comp.EmotionCheekiness;
    emo.Disgust = comp.EmotionDisgust;
    emo.Fear = comp.EmotionFear;
    emo.Grief = comp.EmotionGrief;
    emo.Joy = comp.EmotionJoy;
    emo.OutOfBreath = comp.EmotionOutOfBreath;
    emo.Pain = comp.EmotionPain;
    emo.Sadness = comp.EmotionSadness;
    return emo;
}

void FillComponentReadouts(const FacialPose& pose,
                           const AudioSpectralFeatures& features,
                           const AnimatorAuxOutputs& aux,
                           Components::Audio2Face& comp)
{
    comp.OutJawOpen = pose.GetWeight(FacialChannel::JawOpen);
    comp.OutMouthFunnel = pose.GetWeight(FacialChannel::MouthFunnel);
    comp.OutMouthPucker = pose.GetWeight(FacialChannel::MouthPucker);
    comp.OutSmileAvg =
        0.5f * (pose.GetWeight(FacialChannel::MouthSmileLeft) + pose.GetWeight(FacialChannel::MouthSmileRight));
    comp.OutFrownAvg =
        0.5f * (pose.GetWeight(FacialChannel::MouthFrownLeft) + pose.GetWeight(FacialChannel::MouthFrownRight));
    comp.OutMouthClose = pose.GetWeight(FacialChannel::MouthClose);

    comp.OutBlinkAvg =
        0.5f * (pose.GetWeight(FacialChannel::EyeBlinkLeft) + pose.GetWeight(FacialChannel::EyeBlinkRight));
    comp.OutEyeWideAvg =
        0.5f * (pose.GetWeight(FacialChannel::EyeWideLeft) + pose.GetWeight(FacialChannel::EyeWideRight));
    comp.OutEyeSquintAvg =
        0.5f * (pose.GetWeight(FacialChannel::EyeSquintLeft) + pose.GetWeight(FacialChannel::EyeSquintRight));
    comp.OutLeftEyeYaw = aux.LeftEyeYawDeg;
    comp.OutLeftEyePitch = aux.LeftEyePitchDeg;
    comp.OutRightEyeYaw = aux.RightEyeYawDeg;
    comp.OutRightEyePitch = aux.RightEyePitchDeg;

    comp.OutBrowInnerUp = pose.GetWeight(FacialChannel::BrowInnerUp);
    comp.OutBrowOuterUpAvg =
        0.5f * (pose.GetWeight(FacialChannel::BrowOuterUpLeft) + pose.GetWeight(FacialChannel::BrowOuterUpRight));
    comp.OutBrowDownAvg =
        0.5f * (pose.GetWeight(FacialChannel::BrowDownLeft) + pose.GetWeight(FacialChannel::BrowDownRight));

    comp.OutCheekPuff = pose.GetWeight(FacialChannel::CheekPuff);
    comp.OutCheekSquintAvg =
        0.5f * (pose.GetWeight(FacialChannel::CheekSquintLeft) + pose.GetWeight(FacialChannel::CheekSquintRight));
    comp.OutNoseSneerAvg =
        0.5f * (pose.GetWeight(FacialChannel::NoseSneerLeft) + pose.GetWeight(FacialChannel::NoseSneerRight));
    comp.OutTongueOut = pose.GetWeight(FacialChannel::TongueOut);

    comp.OutEnergyRms = features.RmsEnergy;
    comp.OutLowerTeethOffsetY = aux.LowerTeethOffsetY;
    comp.OutLowerTeethOffsetZ = aux.LowerTeethOffsetZ;
}

std::vector<FacialPose> SampleFacialAnimationCurve(const Components::Audio2Face& comp,
                                                   float durationSeconds,
                                                   float fps,
                                                   const LoadedWavAudio* wavAudio)
{
    const float safeFps = ClampFinite(fps, 1.0f, 120.0f, 30.0f);
    const float safeDuration = ClampFinite(durationSeconds, 1.0f / safeFps, 120.0f, kSyntheticCycleSeconds);
    const size_t frameCount =
        static_cast<size_t>(std::clamp(static_cast<int32>(std::lround(safeDuration * safeFps)), 1, 3600));
    const float dt = 1.0f / safeFps;

    FormantAudio2FaceProvider solver;
    solver.SetConfig(BuildSolverConfigFromComponent(comp));
    solver.SetEmotion(BuildEmotionWeightsFromComponent(comp));
    solver.SetDeltaTimeSeconds(dt);

    std::vector<FacialPose> frames;
    frames.reserve(frameCount);
    std::vector<float> pcm(512u, 0.0f);

    const bool useWav = wavAudio && !wavAudio->Samples.empty() && !comp.UseSyntheticSpeech;
    for (size_t i = 0u; i < frameCount; ++i)
    {
        const float t = static_cast<float>(i) * dt;
        if (useWav)
        {
            const size_t total = wavAudio->Samples.size();
            const size_t start = static_cast<size_t>(t * static_cast<float>(kTargetSampleRateHz));
            if (comp.Looping)
            {
                for (size_t s = 0u; s < pcm.size(); ++s)
                    pcm[s] = wavAudio->Samples[(start + s) % total];
            }
            else if (start < total)
            {
                for (size_t s = 0u; s < pcm.size(); ++s)
                    pcm[s] = (start + s < total) ? wavAudio->Samples[start + s] : 0.0f;
            }
            else
            {
                std::fill(pcm.begin(), pcm.end(), 0.0f);
            }
        }
        else if (comp.UseSyntheticSpeech && (comp.Looping || t < kSyntheticCycleSeconds))
        {
            GenerateSyntheticSpeechFrame(t, static_cast<uint32>(pcm.size()), kTargetSampleRateHz, pcm);
        }
        else
        {
            std::fill(pcm.begin(), pcm.end(), 0.0f);
        }

        AudioPcmFrame audioFrame;
        audioFrame.Samples = pcm;
        audioFrame.SampleRateHz = kTargetSampleRateHz;
        audioFrame.ChannelCount = 1u;

        solver.SetTimeSeconds(t);
        FacialPose pose;
        solver.Evaluate(audioFrame, pose);
        frames.push_back(pose);
    }
    return frames;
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

    FacialPose rawPose;
    MapFormantsToVisemes(m_LastFeatures, m_Config.Gain, rawPose);

    Audio2EmotionWeights inputEmo = m_Emotion;
    Audio2EmotionWeights prefEmo = m_HasExplicitPreferred ? m_PreferredEmotion : m_Emotion;
    if (m_Config.EmotionPostProcess.EnablePreferredEmotion && !m_HasExplicitPreferred)
    {
        inputEmo = InferAcousticEmotion(m_LastFeatures, m_Config.Gain);
        prefEmo = m_Emotion;
    }
    m_LastPostProcessedEmotion =
        m_EmotionPostProcessor.Process(inputEmo, prefEmo, m_Config.EmotionPostProcess, m_DeltaTimeSeconds);
    ApplyEmotionModulation(m_LastPostProcessedEmotion, 1.0f, rawPose);

    FacialPose solvedPose;
    SolveBlendshapesPgd(rawPose, m_PreviousSolvedPose, m_Config, solvedPose);
    m_PreviousSolvedPose = solvedPose;

    m_LastAuxOutputs = AnimatorAuxOutputs{};
    ApplyTongueAndTeethPostProcess(m_LastFeatures, m_Config.Gain, m_Config.Tongue, m_Config.Teeth, solvedPose,
                                   &m_LastAuxOutputs);
    ApplyBlinksAndEyesPostProcess(m_TimeSeconds, m_Config.Eyes, solvedPose, &m_LastAuxOutputs);
    const FacialPose& prevForSkin = m_HasPreviousPose ? m_PreviousPose : solvedPose;
    ApplySkinPostProcess(prevForSkin, m_Config.Skin, m_DeltaTimeSeconds, solvedPose);

    outPose = solvedPose;
    outPose.Clamp();
    m_PreviousPose = outPose;
    m_HasPreviousPose = true;
    return true;
}

void FormantAudio2FaceProvider::Reset()
{
    m_LastFeatures = AudioSpectralFeatures{};
    m_LastAuxOutputs = AnimatorAuxOutputs{};
    m_LastPostProcessedEmotion = Audio2EmotionWeights{};
    m_EmotionPostProcessor.Reset();
    m_PreviousSolvedPose.Reset();
    m_PreviousPose.Reset();
    m_HasPreviousPose = false;
    m_TimeSeconds = 0.0f;
}

} // namespace GameEngine::Audio2Face
