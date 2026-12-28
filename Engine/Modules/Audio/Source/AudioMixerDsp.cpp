#include "Audio/AudioMixerDsp.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine::Audio
{
namespace
{

constexpr float32 kMinFilterFreqHz = 20.0f;
constexpr float32 kMinSampleRate = 8000.0f;
constexpr float32 kMinQ = 0.1f;
constexpr float32 kMaxQ = 24.0f;
constexpr float32 kMinLinearLevel = 1.0e-6f;
constexpr float32 kMinDbLevel = -120.0f;

float32 FlushSubnormal(float32 value)
{
    return (std::fabs(value) < 1.0e-18f) ? 0.0f : value;
}

float32 DbToLinear(float32 db)
{
    if (db <= kMinDbLevel)
        return 0.0f;
    return std::pow(10.0f, db * 0.05f);
}

float32 LinearToDb(float32 linear)
{
    return 20.0f * std::log10(std::max(linear, kMinLinearLevel));
}

float32 TimeMsToCoeff(float32 timeMs, float32 sampleRate)
{
    const float32 seconds = std::max(0.0001f, timeMs * 0.001f);
    return std::exp(-1.0f / (seconds * std::max(kMinSampleRate, sampleRate)));
}

} // namespace

// ── BiquadFilter ───────────────────────────────────────────────────────────

BiquadFilter::BiquadFilter(uint32 sampleRate)
    : m_SampleRate(std::max(8000u, sampleRate))
{
    UpdateCoefficients();
}

void BiquadFilter::SetSampleRate(uint32 sampleRate)
{
    const uint32 clamped = std::max(8000u, sampleRate);
    if (clamped == m_SampleRate)
        return;
    m_SampleRate = clamped;
    UpdateCoefficients();
}

void BiquadFilter::SetParameters(const BiquadParams& params)
{
    if (params == m_Params)
        return;
    m_Params = params;
    UpdateCoefficients();
}

void BiquadFilter::Reset()
{
    m_State.fill(ChannelState{});
}

void BiquadFilter::UpdateCoefficients()
{
    const float64 sr = static_cast<float64>(m_SampleRate);
    const float64 maxFreq = std::max(100.0, 0.45 * sr);
    const float64 freq = std::clamp(
        std::isfinite(m_Params.FrequencyHz) ? static_cast<float64>(m_Params.FrequencyHz) : 1000.0,
        static_cast<float64>(kMinFilterFreqHz),
        maxFreq);
    const float64 gainDb = std::clamp(
        std::isfinite(m_Params.GainDb) ? static_cast<float64>(m_Params.GainDb) : 0.0,
        -36.0,
        36.0);
    const float64 q = std::clamp(
        std::isfinite(m_Params.Q) ? static_cast<float64>(m_Params.Q) : 0.707,
        static_cast<float64>(kMinQ),
        static_cast<float64>(kMaxQ));

    const float64 w0 = (2.0 * std::numbers::pi_v<float64> * freq) / sr;
    const float64 cosW0 = std::cos(w0);
    const float64 sinW0 = std::sin(w0);
    const float64 alpha = sinW0 / (2.0 * q);
    const float64 amp = std::pow(10.0, gainDb / 40.0);
    const float64 beta = 2.0 * std::sqrt(amp) * alpha;

    float64 b0 = 1.0;
    float64 b1 = 0.0;
    float64 b2 = 0.0;
    float64 a0 = 1.0;
    float64 a1 = 0.0;
    float64 a2 = 0.0;

    switch (m_Params.Type)
    {
    case BiquadFilterType::LowShelf:
        b0 = amp * ((amp + 1.0) - (amp - 1.0) * cosW0 + beta);
        b1 = 2.0 * amp * ((amp - 1.0) - (amp + 1.0) * cosW0);
        b2 = amp * ((amp + 1.0) - (amp - 1.0) * cosW0 - beta);
        a0 = (amp + 1.0) + (amp - 1.0) * cosW0 + beta;
        a1 = -2.0 * ((amp - 1.0) + (amp + 1.0) * cosW0);
        a2 = (amp + 1.0) + (amp - 1.0) * cosW0 - beta;
        break;
    case BiquadFilterType::PeakingEq:
        b0 = 1.0 + alpha * amp;
        b1 = -2.0 * cosW0;
        b2 = 1.0 - alpha * amp;
        a0 = 1.0 + alpha / amp;
        a1 = -2.0 * cosW0;
        a2 = 1.0 - alpha / amp;
        break;
    case BiquadFilterType::HighShelf:
        b0 = amp * ((amp + 1.0) + (amp - 1.0) * cosW0 + beta);
        b1 = -2.0 * amp * ((amp - 1.0) + (amp + 1.0) * cosW0);
        b2 = amp * ((amp + 1.0) + (amp - 1.0) * cosW0 - beta);
        a0 = (amp + 1.0) - (amp - 1.0) * cosW0 + beta;
        a1 = 2.0 * ((amp - 1.0) - (amp + 1.0) * cosW0);
        a2 = (amp + 1.0) - (amp - 1.0) * cosW0 - beta;
        break;
    case BiquadFilterType::LowPass:
        b0 = (1.0 - cosW0) * 0.5;
        b1 = 1.0 - cosW0;
        b2 = (1.0 - cosW0) * 0.5;
        a0 = 1.0 + alpha;
        a1 = -2.0 * cosW0;
        a2 = 1.0 - alpha;
        break;
    case BiquadFilterType::HighPass:
        b0 = (1.0 + cosW0) * 0.5;
        b1 = -(1.0 + cosW0);
        b2 = (1.0 + cosW0) * 0.5;
        a0 = 1.0 + alpha;
        a1 = -2.0 * cosW0;
        a2 = 1.0 - alpha;
        break;
    }

    const float64 invA0 = (std::fabs(a0) > 1.0e-12) ? (1.0 / a0) : 1.0;
    m_B0 = b0 * invA0;
    m_B1 = b1 * invA0;
    m_B2 = b2 * invA0;
    m_A1 = a1 * invA0;
    m_A2 = a2 * invA0;
}

float32 BiquadFilter::ProcessSample(float32 input, uint32 channel)
{
    if (channel >= kMaxDspChannels)
        return input;

    const float32 safeIn = std::isfinite(input) ? input : 0.0f;
    ChannelState& st = m_State[channel];
    const float32 out = static_cast<float32>(m_B0 * safeIn + st.Z1);
    st.Z1 = FlushSubnormal(static_cast<float32>(m_B1 * safeIn - m_A1 * out + st.Z2));
    st.Z2 = FlushSubnormal(static_cast<float32>(m_B2 * safeIn - m_A2 * out));
    return out;
}

void BiquadFilter::ProcessInterleaved(std::span<float32> samples, uint32 channels)
{
    if (channels == 0u || samples.empty())
        return;

    const uint32 activeChannels = std::min(channels, kMaxDspChannels);
    const size_t frameCount = samples.size() / channels;
    for (size_t f = 0u; f < frameCount; ++f)
    {
        const size_t base = f * channels;
        for (uint32 ch = 0u; ch < activeChannels; ++ch)
            samples[base + ch] = ProcessSample(samples[base + ch], ch);
    }
}

float32 BiquadFilter::ComputeMagnitudeResponseDb(float32 frequencyHz) const
{
    const float64 sr = static_cast<float64>(m_SampleRate);
    const float64 freq = std::clamp(static_cast<float64>(frequencyHz), 1.0, 0.49 * sr);
    const float64 w = (2.0 * std::numbers::pi_v<float64> * freq) / sr;
    const float64 cosW = std::cos(w);
    const float64 sinW = std::sin(w);
    const float64 cos2W = std::cos(2.0 * w);
    const float64 sin2W = std::sin(2.0 * w);

    const float64 numRe = m_B0 + m_B1 * cosW + m_B2 * cos2W;
    const float64 numIm = -(m_B1 * sinW + m_B2 * sin2W);
    const float64 denRe = 1.0 + m_A1 * cosW + m_A2 * cos2W;
    const float64 denIm = -(m_A1 * sinW + m_A2 * sin2W);

    const float64 numSq = numRe * numRe + numIm * numIm;
    const float64 denSq = std::max(1.0e-18, denRe * denRe + denIm * denIm);
    return static_cast<float32>(10.0 * std::log10(std::max(1.0e-18, numSq / denSq)));
}

// ── ParametricEq3Band ──────────────────────────────────────────────────────

ParametricEqParams ParametricEqParams::Lerp(const ParametricEqParams& a,
                                            const ParametricEqParams& b,
                                            float32 t)
{
    const float32 u = Math::Clamp01(t);
    ParametricEqParams out{};
    out.Enabled = a.Enabled || b.Enabled;
    out.LowFreqHz = Math::Lerp(a.LowFreqHz, b.LowFreqHz, u);
    out.LowGainDb = Math::Lerp(a.LowGainDb, b.LowGainDb, u);
    out.LowQ = Math::Lerp(a.LowQ, b.LowQ, u);
    out.MidFreqHz = Math::Lerp(a.MidFreqHz, b.MidFreqHz, u);
    out.MidGainDb = Math::Lerp(a.MidGainDb, b.MidGainDb, u);
    out.MidQ = Math::Lerp(a.MidQ, b.MidQ, u);
    out.HighFreqHz = Math::Lerp(a.HighFreqHz, b.HighFreqHz, u);
    out.HighGainDb = Math::Lerp(a.HighGainDb, b.HighGainDb, u);
    out.HighQ = Math::Lerp(a.HighQ, b.HighQ, u);
    return out;
}

ParametricEq3Band::ParametricEq3Band(uint32 sampleRate)
    : m_SampleRate(std::max(8000u, sampleRate)),
      m_Low(m_SampleRate),
      m_Mid(m_SampleRate),
      m_High(m_SampleRate)
{
    m_Low.SetParameters(BiquadParams{BiquadFilterType::LowShelf, m_Params.LowFreqHz, m_Params.LowGainDb, m_Params.LowQ});
    m_Mid.SetParameters(BiquadParams{BiquadFilterType::PeakingEq, m_Params.MidFreqHz, m_Params.MidGainDb, m_Params.MidQ});
    m_High.SetParameters(BiquadParams{BiquadFilterType::HighShelf, m_Params.HighFreqHz, m_Params.HighGainDb, m_Params.HighQ});
}

void ParametricEq3Band::SetSampleRate(uint32 sampleRate)
{
    m_SampleRate = std::max(8000u, sampleRate);
    m_Low.SetSampleRate(m_SampleRate);
    m_Mid.SetSampleRate(m_SampleRate);
    m_High.SetSampleRate(m_SampleRate);
}

void ParametricEq3Band::SetParameters(const ParametricEqParams& params)
{
    m_Params = params;
    m_Low.SetParameters(BiquadParams{BiquadFilterType::LowShelf, params.LowFreqHz, params.LowGainDb, params.LowQ});
    m_Mid.SetParameters(BiquadParams{BiquadFilterType::PeakingEq, params.MidFreqHz, params.MidGainDb, params.MidQ});
    m_High.SetParameters(BiquadParams{BiquadFilterType::HighShelf, params.HighFreqHz, params.HighGainDb, params.HighQ});
}

void ParametricEq3Band::Reset()
{
    m_Low.Reset();
    m_Mid.Reset();
    m_High.Reset();
}

void ParametricEq3Band::ProcessInterleaved(std::span<float32> samples, uint32 channels)
{
    if (!m_Params.Enabled || channels == 0u || samples.empty())
        return;

    if (std::fabs(m_Params.LowGainDb) > 1.0e-3f)
        m_Low.ProcessInterleaved(samples, channels);
    if (std::fabs(m_Params.MidGainDb) > 1.0e-3f)
        m_Mid.ProcessInterleaved(samples, channels);
    if (std::fabs(m_Params.HighGainDb) > 1.0e-3f)
        m_High.ProcessInterleaved(samples, channels);
}

float32 ParametricEq3Band::ComputeMagnitudeResponseDb(float32 frequencyHz) const
{
    if (!m_Params.Enabled)
        return 0.0f;
    return m_Low.ComputeMagnitudeResponseDb(frequencyHz) +
           m_Mid.ComputeMagnitudeResponseDb(frequencyHz) +
           m_High.ComputeMagnitudeResponseDb(frequencyHz);
}

// ── BusCompressor ──────────────────────────────────────────────────────────

CompressorParams CompressorParams::Lerp(const CompressorParams& a,
                                        const CompressorParams& b,
                                        float32 t)
{
    const float32 u = Math::Clamp01(t);
    CompressorParams out{};
    out.Enabled = a.Enabled || b.Enabled;
    out.ThresholdDb = Math::Lerp(a.ThresholdDb, b.ThresholdDb, u);
    out.Ratio = Math::Lerp(a.Ratio, b.Ratio, u);
    out.AttackMs = Math::Lerp(a.AttackMs, b.AttackMs, u);
    out.ReleaseMs = Math::Lerp(a.ReleaseMs, b.ReleaseMs, u);
    out.KneeDb = Math::Lerp(a.KneeDb, b.KneeDb, u);
    out.MakeupGainDb = Math::Lerp(a.MakeupGainDb, b.MakeupGainDb, u);
    out.LimiterEnabled = (u < 0.5f) ? a.LimiterEnabled : b.LimiterEnabled;
    out.LimiterCeilingDb = Math::Lerp(a.LimiterCeilingDb, b.LimiterCeilingDb, u);
    out.SidechainSourceBus = (u < 0.5f) ? a.SidechainSourceBus : b.SidechainSourceBus;
    out.SidechainSensitivity = Math::Lerp(a.SidechainSensitivity, b.SidechainSensitivity, u);
    return out;
}

BusCompressor::BusCompressor(uint32 sampleRate)
    : m_SampleRate(std::max(8000u, sampleRate))
{
    UpdateCoefficients();
}

void BusCompressor::SetSampleRate(uint32 sampleRate)
{
    const uint32 clamped = std::max(8000u, sampleRate);
    if (clamped == m_SampleRate)
        return;
    m_SampleRate = clamped;
    UpdateCoefficients();
}

void BusCompressor::SetParameters(const CompressorParams& params)
{
    if (params == m_Params)
        return;
    m_Params = params;
    m_Params.ThresholdDb = std::clamp(
        std::isfinite(params.ThresholdDb) ? params.ThresholdDb : -12.0f, -60.0f, 0.0f);
    m_Params.Ratio = std::clamp(
        std::isfinite(params.Ratio) ? params.Ratio : 4.0f, 1.0f, 100.0f);
    m_Params.AttackMs = std::clamp(
        std::isfinite(params.AttackMs) ? params.AttackMs : 10.0f, 0.1f, 250.0f);
    m_Params.ReleaseMs = std::clamp(
        std::isfinite(params.ReleaseMs) ? params.ReleaseMs : 120.0f, 5.0f, 2000.0f);
    m_Params.KneeDb = std::clamp(
        std::isfinite(params.KneeDb) ? params.KneeDb : 6.0f, 0.0f, 24.0f);
    m_Params.MakeupGainDb = std::clamp(
        std::isfinite(params.MakeupGainDb) ? params.MakeupGainDb : 0.0f, -24.0f, 24.0f);
    m_Params.LimiterCeilingDb = std::clamp(
        std::isfinite(params.LimiterCeilingDb) ? params.LimiterCeilingDb : -0.3f, -24.0f, 0.0f);
    m_Params.SidechainSensitivity = std::clamp(
        std::isfinite(params.SidechainSensitivity) ? params.SidechainSensitivity : 1.0f, 0.0f, 4.0f);
    UpdateCoefficients();
}

void BusCompressor::Reset()
{
    m_Envelope = 0.0f;
    m_LimiterGain = 1.0f;
    m_GainReductionDb = 0.0f;
}

void BusCompressor::UpdateCoefficients()
{
    const float32 sr = static_cast<float32>(m_SampleRate);
    m_AttackCoeff = TimeMsToCoeff(m_Params.AttackMs, sr);
    m_ReleaseCoeff = TimeMsToCoeff(m_Params.ReleaseMs, sr);
    m_LimiterReleaseCoeff = TimeMsToCoeff(50.0f, sr);
}

float32 BusCompressor::ComputeGainReductionDb(float32 inputDb) const
{
    const float32 threshold = m_Params.ThresholdDb;
    const float32 ratio = std::max(1.0f, m_Params.Ratio);
    const float32 knee = std::max(0.0f, m_Params.KneeDb);
    const float32 overDb = inputDb - threshold;

    float32 outputDb = inputDb;
    if (knee > 1.0e-4f && std::fabs(2.0f * overDb) <= knee)
    {
        const float32 d = overDb + knee * 0.5f;
        outputDb = inputDb + ((1.0f / ratio) - 1.0f) * (d * d) / (2.0f * knee);
    }
    else if (overDb > 0.0f)
    {
        outputDb = threshold + overDb / ratio;
    }

    return std::max(0.0f, inputDb - outputDb);
}

void BusCompressor::ProcessInterleaved(std::span<float32> samples,
                                       uint32 channels,
                                       float32 externalSidechainPeak)
{
    if (channels == 0u || samples.empty())
        return;

    const bool useComp = m_Params.Enabled;
    const bool useLimiter = m_Params.LimiterEnabled;
    if (!useComp && !useLimiter)
    {
        m_GainReductionDb = 0.0f;
        return;
    }

    const float32 makeupLin = useComp ? DbToLinear(m_Params.MakeupGainDb) : 1.0f;
    const float32 ceilingLin = DbToLinear(m_Params.LimiterCeilingDb);
    const bool useSidechain = (m_Params.SidechainSourceBus != kInvalidAudioBusId);
    const float32 scLevel =
        useSidechain && std::isfinite(externalSidechainPeak)
            ? std::max(0.0f, externalSidechainPeak) * m_Params.SidechainSensitivity
            : 0.0f;

    const size_t frameCount = samples.size() / channels;
    float32 peakReductionDb = 0.0f;

    for (size_t f = 0u; f < frameCount; ++f)
    {
        const size_t base = f * channels;
        float32 framePeak = 0.0f;
        for (uint32 ch = 0u; ch < channels; ++ch)
        {
            const float32 s = std::isfinite(samples[base + ch]) ? samples[base + ch] : 0.0f;
            samples[base + ch] = s;
            framePeak = std::max(framePeak, std::fabs(s));
        }

        float32 compGain = 1.0f;
        float32 compGrDb = 0.0f;
        if (useComp)
        {
            const float32 detector = useSidechain ? std::max(framePeak, scLevel) : framePeak;
            const float32 coeff = (detector > m_Envelope) ? m_AttackCoeff : m_ReleaseCoeff;
            m_Envelope = FlushSubnormal(coeff * m_Envelope + (1.0f - coeff) * detector);

            const float32 envDb = LinearToDb(m_Envelope);
            compGrDb = ComputeGainReductionDb(envDb);
            compGain = DbToLinear(-compGrDb) * makeupLin;
        }
        else
        {
            m_Envelope = FlushSubnormal(m_ReleaseCoeff * m_Envelope + (1.0f - m_ReleaseCoeff) * framePeak);
        }

        float32 postPeak = 0.0f;
        for (uint32 ch = 0u; ch < channels; ++ch)
        {
            const float32 s = samples[base + ch] * compGain;
            samples[base + ch] = s;
            postPeak = std::max(postPeak, std::fabs(s));
        }

        float32 limGrDb = 0.0f;
        if (useLimiter)
        {
            const float32 targetLimGain =
                (postPeak > ceilingLin && postPeak > kMinLinearLevel) ? (ceilingLin / postPeak) : 1.0f;
            if (targetLimGain < m_LimiterGain)
                m_LimiterGain = targetLimGain;
            else
                m_LimiterGain =
                    m_LimiterReleaseCoeff * m_LimiterGain + (1.0f - m_LimiterReleaseCoeff) * targetLimGain;

            for (uint32 ch = 0u; ch < channels; ++ch)
                samples[base + ch] = std::clamp(samples[base + ch] * m_LimiterGain, -ceilingLin, ceilingLin);

            limGrDb = std::max(0.0f, -LinearToDb(m_LimiterGain));
        }

        peakReductionDb = std::max(peakReductionDb, compGrDb + limGrDb);
    }

    m_GainReductionDb = peakReductionDb;
}

// ── BusDspRack ─────────────────────────────────────────────────────────────

BusDspSettings BusDspSettings::Lerp(const BusDspSettings& a, const BusDspSettings& b, float32 t)
{
    const float32 u = Math::Clamp01(t);
    BusDspSettings out{};
    out.Volume = Math::Lerp(a.Volume, b.Volume, u);
    out.Eq = ParametricEqParams::Lerp(a.Eq, b.Eq, u);
    out.Compressor = CompressorParams::Lerp(a.Compressor, b.Compressor, u);
    out.Bypassed = (u < 0.5f) ? a.Bypassed : b.Bypassed;
    return out;
}

BusDspRack::BusDspRack(uint32 sampleRate)
    : m_Eq(sampleRate),
      m_Compressor(sampleRate)
{
}

void BusDspRack::SetSampleRate(uint32 sampleRate)
{
    m_Eq.SetSampleRate(sampleRate);
    m_Compressor.SetSampleRate(sampleRate);
}

void BusDspRack::SetSettings(const BusDspSettings& settings)
{
    m_Settings = settings;
    m_Eq.SetParameters(settings.Eq);
    m_Compressor.SetParameters(settings.Compressor);
}

void BusDspRack::Reset()
{
    m_Eq.Reset();
    m_Compressor.Reset();
}

void BusDspRack::ProcessInterleaved(std::span<float32> samples,
                                    uint32 channels,
                                    float32 externalSidechainPeak,
                                    bool applyVolume)
{
    if (channels == 0u || samples.empty())
        return;

    if (!m_Settings.Bypassed)
    {
        m_Eq.ProcessInterleaved(samples, channels);
        m_Compressor.ProcessInterleaved(samples, channels, externalSidechainPeak);
    }

    if (applyVolume)
    {
        const float32 vol = std::max(0.0f, std::isfinite(m_Settings.Volume) ? m_Settings.Volume : 1.0f);
        if (std::fabs(vol - 1.0f) > 1.0e-5f)
        {
            for (float32& s : samples)
                s *= vol;
        }
    }
}

// ── MixerSnapshot & MixerSnapshotManager ───────────────────────────────────

MixerSnapshot MixerSnapshot::Lerp(const MixerSnapshot& a, const MixerSnapshot& b, float32 t)
{
    const float32 u = Math::Clamp01(t);
    MixerSnapshot out{};
    out.Name = (u < 1.0f) ? a.Name : b.Name;
    for (uint32 i = 0u; i < kMixerBusCount; ++i)
        out.Buses[i] = BusDspSettings::Lerp(a.Buses[i], b.Buses[i], u);
    out.ReverbRoomSize = Math::Lerp(a.ReverbRoomSize, b.ReverbRoomSize, u);
    out.ReverbDamping = Math::Lerp(a.ReverbDamping, b.ReverbDamping, u);
    out.ReverbWetMix = Math::Lerp(a.ReverbWetMix, b.ReverbWetMix, u);
    return out;
}

void MixerSnapshotManager::SaveSnapshot(const MixerSnapshot& snapshot)
{
    if (snapshot.Name.empty())
        return;
    m_Snapshots.InsertOrAssign(snapshot.Name, snapshot);
}

bool MixerSnapshotManager::RemoveSnapshot(std::string_view name)
{
    return m_Snapshots.Erase(String(name));
}

const MixerSnapshot* MixerSnapshotManager::FindSnapshot(std::string_view name) const
{
    return m_Snapshots.Find(String(name));
}

void MixerSnapshotManager::Clear()
{
    m_Snapshots.Clear();
    m_ActiveSnapshotName.clear();
    m_TransitionDuration = 0.0f;
    m_TransitionElapsed = 0.0f;
    m_Transitioning = false;
    m_ImmediateSnapPending = false;
}

bool MixerSnapshotManager::TransitionTo(std::string_view name,
                                        float32 durationSeconds,
                                        const MixerSnapshot& currentState)
{
    const MixerSnapshot* target = FindSnapshot(name);
    if (!target)
        return false;

    m_FromSnapshot = currentState;
    m_ToSnapshot = *target;
    m_ActiveSnapshotName = target->Name;

    if (!(durationSeconds > 0.0f) || !std::isfinite(durationSeconds))
    {
        m_TransitionDuration = 0.0f;
        m_TransitionElapsed = 0.0f;
        m_Transitioning = false;
        m_ImmediateSnapPending = true;
        return true;
    }

    m_TransitionDuration = durationSeconds;
    m_TransitionElapsed = 0.0f;
    m_Transitioning = true;
    m_ImmediateSnapPending = false;
    return true;
}

bool MixerSnapshotManager::Advance(float32 deltaSeconds, MixerSnapshot& outBlendedState)
{
    if (m_ImmediateSnapPending)
    {
        m_ImmediateSnapPending = false;
        outBlendedState = m_ToSnapshot;
        return true;
    }

    if (!m_Transitioning)
        return false;

    if (deltaSeconds > 0.0f && std::isfinite(deltaSeconds))
        m_TransitionElapsed += deltaSeconds;

    const float32 linearT = (m_TransitionDuration > 0.0f)
                                ? Math::Clamp01(m_TransitionElapsed / m_TransitionDuration)
                                : 1.0f;
    const float32 smoothT = Math::SmoothStep(0.0f, 1.0f, linearT);
    outBlendedState = MixerSnapshot::Lerp(m_FromSnapshot, m_ToSnapshot, smoothT);

    if (linearT >= 1.0f)
    {
        outBlendedState = m_ToSnapshot;
        m_Transitioning = false;
    }
    return true;
}

float32 MixerSnapshotManager::GetTransitionProgress() const
{
    if (m_ImmediateSnapPending)
        return 0.0f;
    if (!m_Transitioning)
        return 1.0f;
    return (m_TransitionDuration > 0.0f)
               ? Math::Clamp01(m_TransitionElapsed / m_TransitionDuration)
               : 1.0f;
}

} // namespace GameEngine::Audio
