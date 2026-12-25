#include "Audio/AdaptiveMusic.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine::Audio
{
namespace
{

constexpr float64 kBoundaryEpsilon = 1.0e-9;
constexpr float64 kMinBpm = 1.0;
constexpr float64 kMaxBpm = 999.0;
constexpr float32 kSilenceDbFloor = -120.0f;
constexpr float32 kLogCurveFloorDb = -60.0f;
constexpr float32 kMinGainForDb = 1.0e-6f;

bool BoundaryMatchesQuantization(const BeatBoundaryEvent& boundary, MusicQuantization quantization)
{
    switch (quantization)
    {
        case MusicQuantization::Immediate:
            return true;
        case MusicQuantization::NextBeat:
            return boundary.IsBeat;
        case MusicQuantization::NextBar:
            return boundary.IsBar;
        case MusicQuantization::NextLoop:
            return boundary.IsLoop;
    }
    return false;
}

float32 ComputeIntensityTargetLevel(const StemConfig& config, float32 intensity)
{
    if (!config.Enabled)
        return 0.0f;

    float32 fadeInFactor = 1.0f;
    if (config.IntensityFull <= config.IntensityMin)
        fadeInFactor = intensity >= config.IntensityMin ? 1.0f : 0.0f;
    else
        fadeInFactor =
            Math::Clamp01((intensity - config.IntensityMin) /
                          (config.IntensityFull - config.IntensityMin));

    float32 fadeOutFactor = 1.0f;
    if (config.IntensityFadeOutEnd <= config.IntensityFadeOutStart)
        fadeOutFactor = intensity < config.IntensityFadeOutStart ? 1.0f : 0.0f;
    else
        fadeOutFactor =
            1.0f - Math::Clamp01((intensity - config.IntensityFadeOutStart) /
                                 (config.IntensityFadeOutEnd - config.IntensityFadeOutStart));

    return Math::Clamp01(fadeInFactor * fadeOutFactor);
}

} // namespace

// ── BeatClock ──────────────────────────────────────────────────────────────

BeatClock::BeatClock(float64 bpm,
                     TimeSignature timeSignature,
                     uint32 subBeatsPerBeat,
                     uint32 loopLengthBars)
{
    SetBpm(bpm);
    SetTimeSignature(timeSignature);
    SetSubBeatsPerBeat(subBeatsPerBeat);
    SetLoopLengthBars(loopLengthBars);
    Reset();
}

void BeatClock::SetBpm(float64 bpm)
{
    if (!std::isfinite(bpm))
        return;
    m_Bpm = std::clamp(bpm, kMinBpm, kMaxBpm);
}

void BeatClock::SetTimeSignature(TimeSignature timeSignature)
{
    m_TimeSignature.BeatsPerBar = std::max(1u, timeSignature.BeatsPerBar);
    m_TimeSignature.BeatUnit = std::max(1u, timeSignature.BeatUnit);
}

void BeatClock::SetSubBeatsPerBeat(uint32 subBeatsPerBeat)
{
    m_SubBeatsPerBeat = std::max(1u, subBeatsPerBeat);
    SyncNextSubBeatIndex();
}

void BeatClock::SetLoopLengthBars(uint32 loopLengthBars)
{
    m_LoopLengthBars = std::max(1u, loopLengthBars);
}

void BeatClock::Reset()
{
    m_TotalBeats = 0.0;
    m_ElapsedSeconds = 0.0;
    m_NextSubBeatIndex = 1u;
}

void BeatClock::SyncNextSubBeatIndex()
{
    const float64 totalSubBeats = m_TotalBeats * static_cast<float64>(m_SubBeatsPerBeat);
    m_NextSubBeatIndex = static_cast<uint64>(std::floor(totalSubBeats + kBoundaryEpsilon)) + 1u;
}

std::vector<BeatBoundaryEvent> BeatClock::Advance(float64 deltaSeconds)
{
    std::vector<BeatBoundaryEvent> events;
    if (!std::isfinite(deltaSeconds) || deltaSeconds <= 0.0)
        return events;

    const float64 prevElapsed = m_ElapsedSeconds;
    const float64 prevTotalSubBeats = m_TotalBeats * static_cast<float64>(m_SubBeatsPerBeat);

    const float64 deltaBeats = deltaSeconds * (m_Bpm / 60.0);
    m_TotalBeats += deltaBeats;
    m_ElapsedSeconds += deltaSeconds;

    const float64 newTotalSubBeats = m_TotalBeats * static_cast<float64>(m_SubBeatsPerBeat);
    const float64 subBeatSpan = newTotalSubBeats - prevTotalSubBeats;
    if (subBeatSpan <= 0.0)
        return events;

    const uint64 subBeatsPerBeat = static_cast<uint64>(m_SubBeatsPerBeat);
    const uint64 beatsPerBar = static_cast<uint64>(m_TimeSignature.BeatsPerBar);
    const uint64 loopLengthBars = static_cast<uint64>(m_LoopLengthBars);

    while (static_cast<float64>(m_NextSubBeatIndex) <= newTotalSubBeats + kBoundaryEpsilon)
    {
        const uint64 subBeatGlobal = m_NextSubBeatIndex;
        const float64 fraction =
            std::clamp((static_cast<float64>(subBeatGlobal) - prevTotalSubBeats) / subBeatSpan,
                       0.0, 1.0);
        const uint64 beatGlobal = subBeatGlobal / subBeatsPerBeat;
        const uint32 subBeatInBeat = static_cast<uint32>(subBeatGlobal % subBeatsPerBeat);
        const uint64 barIndex = beatGlobal / beatsPerBar;
        const uint32 beatInBar = static_cast<uint32>(beatGlobal % beatsPerBar);

        BeatBoundaryEvent event{};
        event.Bar = barIndex;
        event.BeatInBar = beatInBar;
        event.SubBeat = subBeatInBeat;
        event.TotalBeats = static_cast<float64>(subBeatGlobal) / static_cast<float64>(subBeatsPerBeat);
        event.ExactTimeSeconds = prevElapsed + fraction * deltaSeconds;
        event.IsBeat = (subBeatInBeat == 0u);
        event.IsBar = event.IsBeat && (beatInBar == 0u);
        event.IsLoop = event.IsBar && ((barIndex % loopLengthBars) == 0u);
        events.push_back(event);

        ++m_NextSubBeatIndex;
    }

    return events;
}

std::vector<BeatBoundaryEvent> BeatClock::AdvanceSamples(uint64 sampleFrames, uint32 sampleRate)
{
    if (sampleFrames == 0u || sampleRate == 0u)
        return {};
    const float64 deltaSeconds =
        static_cast<float64>(sampleFrames) / static_cast<float64>(sampleRate);
    return Advance(deltaSeconds);
}

MusicalPosition BeatClock::GetPosition() const
{
    MusicalPosition pos{};
    pos.TotalBeats = m_TotalBeats;

    const float64 adjustedBeats = std::max(0.0, m_TotalBeats + kBoundaryEpsilon);
    const float64 wholeBeats = std::floor(adjustedBeats);
    const uint64 beatGlobal = static_cast<uint64>(wholeBeats);
    const uint64 beatsPerBar = static_cast<uint64>(m_TimeSignature.BeatsPerBar);
    const float64 beatsPerBarF = static_cast<float64>(beatsPerBar);
    const float64 beatsPerLoopF = beatsPerBarF * static_cast<float64>(m_LoopLengthBars);

    pos.Bar = beatGlobal / beatsPerBar;
    pos.BeatInBar = static_cast<uint32>(beatGlobal % beatsPerBar);

    const float64 rawPhaseInBeat = Math::Fract(adjustedBeats);
    pos.PhaseInBeat = rawPhaseInBeat <= 2.0 * kBoundaryEpsilon ? 0.0 : rawPhaseInBeat;
    pos.SubBeat = std::min(
        m_SubBeatsPerBeat - 1u,
        static_cast<uint32>(std::floor(pos.PhaseInBeat * static_cast<float64>(m_SubBeatsPerBeat) +
                                       kBoundaryEpsilon)));

    const float64 rawPhaseInBar = Math::Wrap(adjustedBeats, beatsPerBarF) / beatsPerBarF;
    pos.PhaseInBar = rawPhaseInBar <= 2.0 * kBoundaryEpsilon / beatsPerBarF ? 0.0 : rawPhaseInBar;

    const float64 rawPhaseInLoop = Math::Wrap(adjustedBeats, beatsPerLoopF) / beatsPerLoopF;
    pos.PhaseInLoop =
        rawPhaseInLoop <= 2.0 * kBoundaryEpsilon / beatsPerLoopF ? 0.0 : rawPhaseInLoop;
    return pos;
}

float64 BeatClock::GetBeatsUntilNextBeat() const
{
    const float64 phase = Math::Fract(m_TotalBeats);
    if (phase <= kBoundaryEpsilon)
        return 1.0;
    return 1.0 - phase;
}

float64 BeatClock::GetBeatsUntilNextBar() const
{
    const float64 beatsPerBar = static_cast<float64>(m_TimeSignature.BeatsPerBar);
    const float64 posInBar = Math::Wrap(m_TotalBeats, beatsPerBar);
    if (posInBar <= kBoundaryEpsilon)
        return beatsPerBar;
    return beatsPerBar - posInBar;
}

float64 BeatClock::GetBeatsUntilNextLoop() const
{
    const float64 beatsPerLoop =
        static_cast<float64>(m_TimeSignature.BeatsPerBar) * static_cast<float64>(m_LoopLengthBars);
    const float64 posInLoop = Math::Wrap(m_TotalBeats, beatsPerLoop);
    if (posInLoop <= kBoundaryEpsilon)
        return beatsPerLoop;
    return beatsPerLoop - posInLoop;
}

// ── TransitionScheduler ────────────────────────────────────────────────────

void TransitionScheduler::SetActiveSegment(uint32 segmentId)
{
    m_ActiveSegmentId = segmentId;
    m_Pending.reset();
}

void TransitionScheduler::CancelPendingTransition()
{
    m_Pending.reset();
}

std::optional<MusicTransitionEvent> TransitionScheduler::RequestTransition(
    uint32 targetSegmentId,
    MusicQuantization quantization,
    const BeatClock& clock)
{
    if (targetSegmentId == m_ActiveSegmentId)
    {
        m_Pending.reset();
        return std::nullopt;
    }

    if (quantization == MusicQuantization::Immediate)
    {
        const MusicalPosition pos = clock.GetPosition();
        MusicTransitionEvent event{};
        event.FromSegmentId = m_ActiveSegmentId;
        event.ToSegmentId = targetSegmentId;
        event.Quantization = quantization;
        event.TriggerTimeSeconds = clock.GetElapsedSeconds();
        event.Bar = pos.Bar;
        event.BeatInBar = pos.BeatInBar;

        m_ActiveSegmentId = targetSegmentId;
        m_Pending.reset();
        return event;
    }

    m_Pending = PendingTransition{targetSegmentId, quantization};
    return std::nullopt;
}

std::vector<MusicTransitionEvent> TransitionScheduler::ProcessBoundaries(
    std::span<const BeatBoundaryEvent> boundaries)
{
    std::vector<MusicTransitionEvent> events;
    if (!m_Pending.has_value())
        return events;

    for (const BeatBoundaryEvent& boundary : boundaries)
    {
        if (!m_Pending.has_value())
            break;
        if (!BoundaryMatchesQuantization(boundary, m_Pending->Quantization))
            continue;

        MusicTransitionEvent event{};
        event.FromSegmentId = m_ActiveSegmentId;
        event.ToSegmentId = m_Pending->TargetSegmentId;
        event.Quantization = m_Pending->Quantization;
        event.TriggerTimeSeconds = boundary.ExactTimeSeconds;
        event.Bar = boundary.Bar;
        event.BeatInBar = boundary.BeatInBar;
        events.push_back(event);

        m_ActiveSegmentId = m_Pending->TargetSegmentId;
        m_Pending.reset();
    }
    return events;
}

// ── StemMixer ──────────────────────────────────────────────────────────────

bool StemMixer::AddStem(const StemConfig& config)
{
    if (FindStem(config.Id) != nullptr)
        return false;

    StemState state{};
    state.Config = config;
    state.Config.BaseGain = std::clamp(config.BaseGain, 0.0f, 2.0f);
    state.Config.FadeInSeconds = std::max(0.0f, config.FadeInSeconds);
    state.Config.FadeOutSeconds = std::max(0.0f, config.FadeOutSeconds);
    state.TargetLevel = ComputeIntensityTargetLevel(state.Config, m_Intensity);
    state.CurrentLevel = 0.0f;
    m_Stems.push_back(std::move(state));
    return true;
}

bool StemMixer::RemoveStem(uint32 stemId)
{
    const auto it = std::find_if(m_Stems.begin(), m_Stems.end(),
                                 [stemId](const StemState& s) { return s.Config.Id == stemId; });
    if (it == m_Stems.end())
        return false;
    m_Stems.erase(it);
    return true;
}

void StemMixer::Clear()
{
    m_Stems.clear();
}

void StemMixer::SetIntensity(float32 intensity)
{
    if (!std::isfinite(intensity))
        return;
    m_Intensity = Math::Clamp01(intensity);
    RecomputeTargets();
}

void StemMixer::SetStemMuted(uint32 stemId, bool muted)
{
    if (StemState* stem = FindStem(stemId))
        stem->Config.Muted = muted;
}

void StemMixer::SetStemSolo(uint32 stemId, bool solo)
{
    if (StemState* stem = FindStem(stemId))
        stem->Config.Solo = solo;
}

void StemMixer::SetStemBaseGain(uint32 stemId, float32 baseGain)
{
    if (!std::isfinite(baseGain))
        return;
    if (StemState* stem = FindStem(stemId))
        stem->Config.BaseGain = std::clamp(baseGain, 0.0f, 2.0f);
}

void StemMixer::SetStemFadeCurve(uint32 stemId, StemFadeCurve curve)
{
    if (StemState* stem = FindStem(stemId))
        stem->Config.Curve = curve;
}

void StemMixer::SetStemEnabled(uint32 stemId, bool enabled)
{
    if (StemState* stem = FindStem(stemId))
    {
        stem->Config.Enabled = enabled;
        stem->TargetLevel = ComputeIntensityTargetLevel(stem->Config, m_Intensity);
    }
}

void StemMixer::Advance(float32 deltaSeconds)
{
    if (!std::isfinite(deltaSeconds) || deltaSeconds <= 0.0f)
        return;

    for (StemState& stem : m_Stems)
    {
        if (stem.TargetLevel > stem.CurrentLevel)
        {
            if (stem.Config.FadeInSeconds <= 1.0e-5f)
                stem.CurrentLevel = stem.TargetLevel;
            else
                stem.CurrentLevel =
                    Math::MoveTowards(stem.CurrentLevel, stem.TargetLevel,
                                      deltaSeconds / stem.Config.FadeInSeconds);
        }
        else if (stem.TargetLevel < stem.CurrentLevel)
        {
            if (stem.Config.FadeOutSeconds <= 1.0e-5f)
                stem.CurrentLevel = stem.TargetLevel;
            else
                stem.CurrentLevel =
                    Math::MoveTowards(stem.CurrentLevel, stem.TargetLevel,
                                      deltaSeconds / stem.Config.FadeOutSeconds);
        }
    }
}

void StemMixer::SnapToTargets()
{
    for (StemState& stem : m_Stems)
        stem.CurrentLevel = stem.TargetLevel;
}

float32 StemMixer::GetStemGain(uint32 stemId) const
{
    const StemState* stem = FindStem(stemId);
    if (stem == nullptr)
        return 0.0f;
    if (stem->Config.Muted)
        return 0.0f;
    if (HasAnySolo() && !stem->Config.Solo)
        return 0.0f;
    return ApplyFadeCurve(stem->CurrentLevel, stem->Config.Curve) * stem->Config.BaseGain;
}

float32 StemMixer::GetStemGainDb(uint32 stemId) const
{
    return LinearToDecibels(GetStemGain(stemId));
}

float32 StemMixer::GetStemTargetGain(uint32 stemId) const
{
    const StemState* stem = FindStem(stemId);
    if (stem == nullptr)
        return 0.0f;
    if (stem->Config.Muted)
        return 0.0f;
    if (HasAnySolo() && !stem->Config.Solo)
        return 0.0f;
    return ApplyFadeCurve(stem->TargetLevel, stem->Config.Curve) * stem->Config.BaseGain;
}

float32 StemMixer::LinearToDecibels(float32 linearGain)
{
    if (!std::isfinite(linearGain) || linearGain <= kMinGainForDb)
        return kSilenceDbFloor;
    return 20.0f * std::log10(linearGain);
}

float32 StemMixer::DecibelsToLinear(float32 decibels)
{
    if (!std::isfinite(decibels) || decibels <= kSilenceDbFloor)
        return 0.0f;
    return std::pow(10.0f, decibels * 0.05f);
}

float32 StemMixer::ApplyFadeCurve(float32 normalizedLevel, StemFadeCurve curve)
{
    const float32 t = Math::Clamp01(normalizedLevel);
    switch (curve)
    {
        case StemFadeCurve::Linear:
            return t;
        case StemFadeCurve::EqualPower:
            return std::sin(t * 0.5f * std::numbers::pi_v<float32>);
        case StemFadeCurve::LogarithmicDb:
            if (t <= 0.0f)
                return 0.0f;
            if (t >= 1.0f)
                return 1.0f;
            return DecibelsToLinear(Math::Lerp(kLogCurveFloorDb, 0.0f, t));
        case StemFadeCurve::SmoothStep:
            return Math::SmoothStep(0.0f, 1.0f, t);
    }
    return t;
}

StemMixer::StemState* StemMixer::FindStem(uint32 stemId)
{
    for (StemState& stem : m_Stems)
    {
        if (stem.Config.Id == stemId)
            return &stem;
    }
    return nullptr;
}

const StemMixer::StemState* StemMixer::FindStem(uint32 stemId) const
{
    for (const StemState& stem : m_Stems)
    {
        if (stem.Config.Id == stemId)
            return &stem;
    }
    return nullptr;
}

void StemMixer::RecomputeTargets()
{
    for (StemState& stem : m_Stems)
        stem.TargetLevel = ComputeIntensityTargetLevel(stem.Config, m_Intensity);
}

bool StemMixer::HasAnySolo() const
{
    for (const StemState& stem : m_Stems)
    {
        if (stem.Config.Solo)
            return true;
    }
    return false;
}

} // namespace GameEngine::Audio
