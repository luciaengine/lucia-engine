#include "Audio/BinauralSpatializer.h"

#include "Audio/SpatializerHandedness.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine::Audio
{
namespace
{

constexpr float32 kMinSampleRate = 8000.0f;
constexpr float32 kOpenCutoffHz = 20000.0f;
constexpr float32 kShadowCutoffHz = 1800.0f;
constexpr float32 kMaxBackCutoffDrop = 0.30f;
constexpr float32 kIpsilateralBoost = 0.12f;
constexpr float32 kContralateralAttenuation = 0.42f;
constexpr float32 kMaxDelaySamples = static_cast<float32>(BinauralSpatializer::kDelayBufferSize - 4u);
constexpr float32 kSlewTimeSeconds = 0.008f;

float32 FlushSubnormal(float32 value)
{
    return (std::fabs(value) < 1.0e-18f) ? 0.0f : value;
}

} // namespace

BinauralSpatializer::BinauralSpatializer(const BinauralConfig& config)
{
    Configure(config);
    Reset();
}

void BinauralSpatializer::Configure(const BinauralConfig& config)
{
    m_Config = config;
    m_Config.SampleRate = std::max(8000u, config.SampleRate);
    m_Config.HeadRadiusMeters =
        (std::isfinite(config.HeadRadiusMeters) && config.HeadRadiusMeters > 0.0f)
            ? std::clamp(config.HeadRadiusMeters, 0.01f, 0.50f)
            : kDefaultHeadRadiusMeters;
    m_Config.SpeedOfSoundMetersPerSecond =
        (std::isfinite(config.SpeedOfSoundMetersPerSecond) &&
         config.SpeedOfSoundMetersPerSecond > 1.0f)
            ? config.SpeedOfSoundMetersPerSecond
            : 343.0f;

    const float32 sr = static_cast<float32>(m_Config.SampleRate);
    m_SlewCoeff = 1.0f - std::exp(-1.0f / std::max(1.0f, kSlewTimeSeconds * sr));

    m_TargetParams = ComputeParameters(Mathematics::Vector3(0.0f, 0.0f, 1.0f));
    m_TargetCoeffL = CutoffToOnePoleCoeff(m_TargetParams.HeadShadowCutoffHzL);
    m_TargetCoeffR = CutoffToOnePoleCoeff(m_TargetParams.HeadShadowCutoffHzR);
}

void BinauralSpatializer::Reset()
{
    m_DelayBuffer.fill(0.0f);
    m_WriteIndex = 0u;
    m_FilterStateL = 0.0f;
    m_FilterStateR = 0.0f;

    m_CurDelayL = m_TargetParams.DelaySamplesL;
    m_CurDelayR = m_TargetParams.DelaySamplesR;
    m_CurGainL = m_TargetParams.GainL;
    m_CurGainR = m_TargetParams.GainR;
    m_CurCoeffL = m_TargetCoeffL;
    m_CurCoeffR = m_TargetCoeffR;
}

float32 BinauralSpatializer::ComputeWoodworthItdSeconds(float32 lateralAngleRadians,
                                                        float32 headRadiusMeters,
                                                        float32 speedOfSoundMetersPerSecond)
{
    const float32 safeRadius = std::max(0.0f, headRadiusMeters);
    const float32 safeSpeed = std::max(1.0f, speedOfSoundMetersPerSecond);
    const float32 absAngle = std::clamp(std::fabs(lateralAngleRadians),
                                        0.0f,
                                        std::numbers::pi_v<float32> * 0.5f);
    return (safeRadius / safeSpeed) * (absAngle + std::sin(absAngle));
}

Mathematics::Vector3 BinauralSpatializer::WorldOffsetToListenerLocal(
    const Mathematics::Vector3& worldOffset,
    const Mathematics::Vector3& listenerForward,
    const Mathematics::Vector3& listenerUp)
{
    const Mathematics::Vector3 forward =
        listenerForward.NormalizeOr(Mathematics::Vector3(0.0f, 0.0f, 1.0f));
    const Mathematics::Vector3 upHint =
        listenerUp.NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));

    // Match SpatializerHandedness.h: left-handed +Z forward puts right ear at +X.
    const Mathematics::Vector3 rawRight = kMiniaudioListenerLeftHanded
                                              ? Mathematics::Vector3::Cross(upHint, forward)
                                              : Mathematics::Vector3::Cross(forward, upHint);
    const Mathematics::Vector3 right = rawRight.NormalizeOr(Mathematics::Vector3(1.0f, 0.0f, 0.0f));
    const Mathematics::Vector3 up =
        (kMiniaudioListenerLeftHanded ? Mathematics::Vector3::Cross(forward, right)
                                      : Mathematics::Vector3::Cross(right, forward))
            .NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));

    return Mathematics::Vector3{
        Mathematics::Vector3::Dot(worldOffset, right),
        Mathematics::Vector3::Dot(worldOffset, up),
        Mathematics::Vector3::Dot(worldOffset, forward),
    };
}

BinauralParameters BinauralSpatializer::ComputeParameters(
    const Mathematics::Vector3& listenerLocalDirection) const
{
    BinauralParameters params{};
    const float32 len = listenerLocalDirection.Length();
    if (len <= 1.0e-6f || !std::isfinite(len))
    {
        params.DelaySamplesL = kBaseDelaySamples;
        params.DelaySamplesR = kBaseDelaySamples;
        return params;
    }

    const Mathematics::Vector3 dir = listenerLocalDirection * (1.0f / len);
    const float32 sinAlpha = std::clamp(dir.x, -1.0f, 1.0f);
    const float32 lateralAngle = std::asin(sinAlpha);

    params.AzimuthRadians = std::atan2(dir.x, dir.z);
    params.ElevationRadians = std::asin(std::clamp(dir.y, -1.0f, 1.0f));

    const float32 unsignedItd = ComputeWoodworthItdSeconds(
        lateralAngle, m_Config.HeadRadiusMeters, m_Config.SpeedOfSoundMetersPerSecond);
    params.ItdSeconds = (dir.x >= 0.0f) ? unsignedItd : -unsignedItd;

    const float32 sr = std::max(kMinSampleRate, static_cast<float32>(m_Config.SampleRate));
    const float32 delayDeltaSamples = unsignedItd * sr;

    if (dir.x >= 0.0f)
    {
        // Source to right (+X): right ear leads, left ear delayed.
        params.DelaySamplesR = kBaseDelaySamples;
        params.DelaySamplesL = std::min(kMaxDelaySamples, kBaseDelaySamples + delayDeltaSamples);
    }
    else
    {
        // Source to left (-X): left ear leads, right ear delayed.
        params.DelaySamplesL = kBaseDelaySamples;
        params.DelaySamplesR = std::min(kMaxDelaySamples, kBaseDelaySamples + delayDeltaSamples);
    }

    // Spherical-head ILD broadband gain: gentle ipsilateral boost, stronger contralateral drop.
    const float32 cosPhiR = sinAlpha;
    const float32 cosPhiL = -sinAlpha;
    params.GainR = (cosPhiR >= 0.0f)
                       ? (1.0f + kIpsilateralBoost * cosPhiR)
                       : (1.0f + kContralateralAttenuation * cosPhiR);
    params.GainL = (cosPhiL >= 0.0f)
                       ? (1.0f + kIpsilateralBoost * cosPhiL)
                       : (1.0f + kContralateralAttenuation * cosPhiL);

    // Subtle symmetric pinna attenuation for sources behind the listener.
    const float32 backFactor = Math::Clamp01(-dir.z);
    const float32 backCutoffScale = 1.0f - kMaxBackCutoffDrop * backFactor;

    // Shadow factor is 0 on ipsilateral/median side and 1 directly opposite the ear.
    const float32 shadowL = Math::Clamp01(-cosPhiL);
    const float32 shadowR = Math::Clamp01(-cosPhiR);
    params.HeadShadowCutoffHzL =
        Math::Lerp(kOpenCutoffHz, kShadowCutoffHz, shadowL) * backCutoffScale;
    params.HeadShadowCutoffHzR =
        Math::Lerp(kOpenCutoffHz, kShadowCutoffHz, shadowR) * backCutoffScale;

    return params;
}

void BinauralSpatializer::SetDirection(const Mathematics::Vector3& listenerLocalDirection,
                                       bool snapImmediately)
{
    m_TargetParams = ComputeParameters(listenerLocalDirection);
    m_TargetCoeffL = CutoffToOnePoleCoeff(m_TargetParams.HeadShadowCutoffHzL);
    m_TargetCoeffR = CutoffToOnePoleCoeff(m_TargetParams.HeadShadowCutoffHzR);

    if (snapImmediately)
    {
        m_CurDelayL = m_TargetParams.DelaySamplesL;
        m_CurDelayR = m_TargetParams.DelaySamplesR;
        m_CurGainL = m_TargetParams.GainL;
        m_CurGainR = m_TargetParams.GainR;
        m_CurCoeffL = m_TargetCoeffL;
        m_CurCoeffR = m_TargetCoeffR;
    }
}

float32 BinauralSpatializer::CutoffToOnePoleCoeff(float32 cutoffHz) const
{
    const float32 sr = std::max(kMinSampleRate, static_cast<float32>(m_Config.SampleRate));
    const float32 maxSafe = std::min(20000.0f, 0.45f * sr);
    const float32 clamped = std::clamp(cutoffHz, 100.0f, maxSafe);
    if (clamped >= maxSafe - 1.0f)
        return 1.0f;
    return std::clamp(
        1.0f - std::exp((-2.0f * std::numbers::pi_v<float32> * clamped) / sr),
        0.001f,
        1.0f);
}

float32 BinauralSpatializer::ReadDelayedSample(float32 delaySamples) const
{
    const float32 clampedDelay = std::clamp(delaySamples, kBaseDelaySamples, kMaxDelaySamples);
    const size_t intDelay = static_cast<size_t>(std::floor(clampedDelay));
    const float32 frac = clampedDelay - static_cast<float32>(intDelay);

    if (m_Config.Interpolation == DelayInterpolationMode::Linear)
    {
        const float32 s0 = m_DelayBuffer[(m_WriteIndex - intDelay) & kDelayMask];
        const float32 s1 = m_DelayBuffer[(m_WriteIndex - intDelay - 1u) & kDelayMask];
        return Math::Lerp(s0, s1, frac);
    }

    // 4-point cubic Hermite (Catmull-Rom) interpolation. kBaseDelaySamples >= 2 guarantees
    // every tap index stays strictly causal relative to m_WriteIndex.
    const float32 y0 = m_DelayBuffer[(m_WriteIndex - intDelay + 1u) & kDelayMask];
    const float32 y1 = m_DelayBuffer[(m_WriteIndex - intDelay) & kDelayMask];
    const float32 y2 = m_DelayBuffer[(m_WriteIndex - intDelay - 1u) & kDelayMask];
    const float32 y3 = m_DelayBuffer[(m_WriteIndex - intDelay - 2u) & kDelayMask];

    const float32 c0 = y1;
    const float32 c1 = 0.5f * (y2 - y0);
    const float32 c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    const float32 c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * frac + c2) * frac + c1) * frac + c0;
}

void BinauralSpatializer::AdvanceSample(float32 monoSample, float32& outLeft, float32& outRight)
{
    m_CurDelayL += (m_TargetParams.DelaySamplesL - m_CurDelayL) * m_SlewCoeff;
    m_CurDelayR += (m_TargetParams.DelaySamplesR - m_CurDelayR) * m_SlewCoeff;
    m_CurGainL += (m_TargetParams.GainL - m_CurGainL) * m_SlewCoeff;
    m_CurGainR += (m_TargetParams.GainR - m_CurGainR) * m_SlewCoeff;
    m_CurCoeffL += (m_TargetCoeffL - m_CurCoeffL) * m_SlewCoeff;
    m_CurCoeffR += (m_TargetCoeffR - m_CurCoeffR) * m_SlewCoeff;

    m_DelayBuffer[m_WriteIndex] = std::isfinite(monoSample) ? monoSample : 0.0f;

    const float32 delayedL = ReadDelayedSample(m_CurDelayL) * m_CurGainL;
    const float32 delayedR = ReadDelayedSample(m_CurDelayR) * m_CurGainR;

    m_FilterStateL = FlushSubnormal(m_FilterStateL + m_CurCoeffL * (delayedL - m_FilterStateL));
    m_FilterStateR = FlushSubnormal(m_FilterStateR + m_CurCoeffR * (delayedR - m_FilterStateR));

    outLeft = m_FilterStateL;
    outRight = m_FilterStateR;

    m_WriteIndex = (m_WriteIndex + 1u) & kDelayMask;
}

void BinauralSpatializer::ProcessStereoBlock(std::span<const float32> monoInput,
                                             std::span<float32> leftOut,
                                             std::span<float32> rightOut)
{
    const size_t n = std::min({monoInput.size(), leftOut.size(), rightOut.size()});
    for (size_t i = 0u; i < n; ++i)
        AdvanceSample(monoInput[i], leftOut[i], rightOut[i]);
}

void BinauralSpatializer::ProcessInterleavedStereo(std::span<float32> interleavedSamples,
                                                   uint32 channels)
{
    if (channels == 0u)
        return;
    const size_t frameCount = interleavedSamples.size() / channels;
    if (channels == 1u)
    {
        for (size_t f = 0u; f < frameCount; ++f)
        {
            float32 outL = 0.0f;
            float32 outR = 0.0f;
            AdvanceSample(interleavedSamples[f], outL, outR);
            interleavedSamples[f] = 0.5f * (outL + outR);
        }
        return;
    }

    const float32 invChannels = 1.0f / static_cast<float32>(channels);
    for (size_t f = 0u; f < frameCount; ++f)
    {
        const size_t base = f * channels;
        float32 mono = 0.0f;
        for (uint32 ch = 0u; ch < channels; ++ch)
            mono += interleavedSamples[base + ch];
        mono *= invChannels;

        float32 outL = 0.0f;
        float32 outR = 0.0f;
        AdvanceSample(mono, outL, outR);
        interleavedSamples[base] = outL;
        interleavedSamples[base + 1u] = outR;
        for (uint32 ch = 2u; ch < channels; ++ch)
            interleavedSamples[base + ch] = 0.0f;
    }
}

} // namespace GameEngine::Audio
