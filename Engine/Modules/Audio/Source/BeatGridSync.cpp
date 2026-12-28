#include "Audio/BeatGridSync.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Audio
{
namespace
{

constexpr float64 kBoundaryEpsilon = 1.0e-9;
constexpr float64 kMinBpm = 1.0;
constexpr float64 kMaxBpm = 999.0;

float64 SanitizeBpm(float64 bpm)
{
    return std::isfinite(bpm) ? std::clamp(bpm, kMinBpm, kMaxBpm) : 120.0;
}

TimeSignature SanitizeMeter(TimeSignature meter)
{
    return TimeSignature{
        std::max(1u, meter.BeatsPerBar),
        std::max(1u, meter.BeatUnit),
    };
}

} // namespace

BeatGridSync::BeatGridSync(uint32 sampleRate, float64 defaultBpm, TimeSignature defaultMeter)
    : m_SampleRate(std::max(1u, sampleRate))
{
    Clear(defaultBpm, defaultMeter);
}

void BeatGridSync::SetSampleRate(uint32 sampleRate)
{
    m_SampleRate = std::max(1u, sampleRate);
}

void BeatGridSync::Clear(float64 defaultBpm, TimeSignature defaultMeter)
{
    m_Segments.clear();
    CompiledSegment segment{};
    segment.StartBeat = 0.0;
    segment.StartTimeSeconds = 0.0;
    segment.Bpm = SanitizeBpm(defaultBpm);
    segment.Meter = SanitizeMeter(defaultMeter);
    segment.StartBar = 0u;
    m_Segments.push_back(segment);
}

void BeatGridSync::SetTempoMap(std::span<const TempoMapEntry> entries)
{
    if (entries.empty())
    {
        Clear();
        return;
    }

    std::vector<TempoMapEntry> sorted;
    sorted.reserve(entries.size());
    for (const TempoMapEntry& entry : entries)
    {
        if (!std::isfinite(entry.StartBeat) || entry.StartBeat < 0.0)
            continue;
        sorted.push_back(TempoMapEntry{
            entry.StartBeat,
            SanitizeBpm(entry.Bpm),
            SanitizeMeter(entry.Meter),
        });
    }

    if (sorted.empty())
    {
        Clear();
        return;
    }

    std::stable_sort(sorted.begin(),
                     sorted.end(),
                     [](const TempoMapEntry& lhs, const TempoMapEntry& rhs) {
                         return lhs.StartBeat < rhs.StartBeat;
                     });

    // Deduplicate entries with matching StartBeat; last authored entry wins.
    std::vector<TempoMapEntry> deduped;
    deduped.reserve(sorted.size());
    for (const TempoMapEntry& entry : sorted)
    {
        if (!deduped.empty() && std::fabs(entry.StartBeat - deduped.back().StartBeat) <= kBoundaryEpsilon)
            deduped.back() = entry;
        else
            deduped.push_back(entry);
    }

    if (deduped.front().StartBeat > kBoundaryEpsilon)
        deduped.insert(deduped.begin(), TempoMapEntry{0.0, 120.0, TimeSignature{4u, 4u}});
    else
        deduped.front().StartBeat = 0.0;

    m_Segments.clear();
    m_Segments.reserve(deduped.size());
    for (const TempoMapEntry& entry : deduped)
    {
        CompiledSegment compiled{};
        compiled.StartBeat = entry.StartBeat;
        compiled.Bpm = entry.Bpm;
        compiled.Meter = entry.Meter;

        if (!m_Segments.empty())
        {
            const CompiledSegment& previous = m_Segments.back();
            const float64 deltaBeats = entry.StartBeat - previous.StartBeat;
            compiled.StartTimeSeconds = previous.StartTimeSeconds + deltaBeats * (60.0 / previous.Bpm);

            const float64 prevBeatsPerBar = static_cast<float64>(previous.Meter.BeatsPerBar);
            const float64 fullBars = std::floor((deltaBeats + kBoundaryEpsilon) / prevBeatsPerBar);
            const float64 remainder = deltaBeats - fullBars * prevBeatsPerBar;
            compiled.StartBar = previous.StartBar + static_cast<uint64>(fullBars) +
                                (remainder > kBoundaryEpsilon ? 1u : 0u);
        }

        m_Segments.push_back(compiled);
    }
}

size_t BeatGridSync::FindSegmentByBeat(float64 totalBeats) const
{
    const auto upper = std::upper_bound(
        m_Segments.begin(),
        m_Segments.end(),
        totalBeats + kBoundaryEpsilon,
        [](float64 value, const CompiledSegment& segment) { return value < segment.StartBeat; });
    if (upper == m_Segments.begin())
        return 0u;
    return static_cast<size_t>((upper - m_Segments.begin()) - 1);
}

size_t BeatGridSync::FindSegmentByTime(float64 timeSeconds) const
{
    const auto upper = std::upper_bound(
        m_Segments.begin(),
        m_Segments.end(),
        timeSeconds + kBoundaryEpsilon,
        [](float64 value, const CompiledSegment& segment) {
            return value < segment.StartTimeSeconds;
        });
    if (upper == m_Segments.begin())
        return 0u;
    return static_cast<size_t>((upper - m_Segments.begin()) - 1);
}

float64 BeatGridSync::SecondsToBeat(float64 seconds) const
{
    if (!std::isfinite(seconds) || seconds <= 0.0)
        return 0.0;

    const size_t segmentIndex = FindSegmentByTime(seconds);
    const CompiledSegment& segment = m_Segments[segmentIndex];
    const float64 elapsedInSegment = std::max(0.0, seconds - segment.StartTimeSeconds);
    return segment.StartBeat + elapsedInSegment * (segment.Bpm / 60.0);
}

float64 BeatGridSync::BeatToSeconds(float64 totalBeats) const
{
    if (!std::isfinite(totalBeats) || totalBeats <= 0.0)
        return 0.0;

    const size_t segmentIndex = FindSegmentByBeat(totalBeats);
    const CompiledSegment& segment = m_Segments[segmentIndex];
    const float64 beatsInSegment = std::max(0.0, totalBeats - segment.StartBeat);
    return segment.StartTimeSeconds + beatsInSegment * (60.0 / segment.Bpm);
}

float64 BeatGridSync::SampleToBeat(uint64 sampleIndex) const
{
    return SecondsToBeat(static_cast<float64>(sampleIndex) / static_cast<float64>(m_SampleRate));
}

uint64 BeatGridSync::BeatToSample(float64 totalBeats) const
{
    const float64 seconds = BeatToSeconds(totalBeats);
    return static_cast<uint64>(std::max<int64>(0, std::llround(seconds * static_cast<float64>(m_SampleRate))));
}

BeatGridPosition BeatGridSync::GetPositionAtSample(uint64 sampleIndex) const
{
    BeatGridPosition position{};
    position.SampleIndex = sampleIndex;
    position.TimeSeconds = static_cast<float64>(sampleIndex) / static_cast<float64>(m_SampleRate);

    const size_t segmentIndex = FindSegmentByTime(position.TimeSeconds);
    const CompiledSegment& segment = m_Segments[segmentIndex];
    const float64 elapsedInSegment = std::max(0.0, position.TimeSeconds - segment.StartTimeSeconds);
    const float64 beatsInSegment = elapsedInSegment * (segment.Bpm / 60.0);
    const float64 adjustedBeatsInSegment = std::max(0.0, beatsInSegment + kBoundaryEpsilon);
    const float64 beatsPerBarF = static_cast<float64>(segment.Meter.BeatsPerBar);
    const uint64 barInSegment = static_cast<uint64>(std::floor(adjustedBeatsInSegment / beatsPerBarF));

    position.SegmentIndex = segmentIndex;
    position.TotalBeats = segment.StartBeat + beatsInSegment;
    position.Bpm = segment.Bpm;
    position.Meter = segment.Meter;
    position.Bar = segment.StartBar + barInSegment;

    const float64 beatInBarFloat = Math::Wrap(adjustedBeatsInSegment, beatsPerBarF);
    position.BeatInBar = std::min(segment.Meter.BeatsPerBar - 1u, static_cast<uint32>(std::floor(beatInBarFloat)));

    const float64 rawPhaseInBeat = Math::Fract(adjustedBeatsInSegment);
    position.PhaseInBeat = (rawPhaseInBeat <= 2.0 * kBoundaryEpsilon) ? 0.0 : rawPhaseInBeat;

    const float64 rawPhaseInBar = beatInBarFloat / beatsPerBarF;
    position.PhaseInBar = (rawPhaseInBar <= 2.0 * kBoundaryEpsilon / beatsPerBarF) ? 0.0 : rawPhaseInBar;
    return position;
}

uint64 BeatGridSync::QuantizeToStep(uint64 sampleIndex, float64 stepBeats, bool includeCurrent) const
{
    const float64 currentBeat = SampleToBeat(sampleIndex);
    const float64 scaled = currentBeat / stepBeats;
    const float64 nearest = std::round(scaled);
    if (includeCurrent && BeatToSample(nearest * stepBeats) == sampleIndex)
        return sampleIndex;

    const float64 nextIndex =
        includeCurrent ? std::ceil(scaled - kBoundaryEpsilon) : std::floor(scaled + kBoundaryEpsilon) + 1.0;
    const uint64 candidateSample = BeatToSample(nextIndex * stepBeats);
    if (!includeCurrent && candidateSample <= sampleIndex)
        return BeatToSample((nextIndex + 1.0) * stepBeats);
    return candidateSample;
}

uint64 BeatGridSync::QuantizeToNextBeat(uint64 sampleIndex, bool includeCurrent) const
{
    return QuantizeToStep(sampleIndex, 1.0, includeCurrent);
}

uint64 BeatGridSync::QuantizeToNextSubdivision(uint64 sampleIndex,
                                               uint32 subdivisionsPerBeat,
                                               bool includeCurrent) const
{
    const uint32 safeSubdivisions = std::max(1u, subdivisionsPerBeat);
    return QuantizeToStep(sampleIndex, 1.0 / static_cast<float64>(safeSubdivisions), includeCurrent);
}

uint64 BeatGridSync::QuantizeToNextBar(uint64 sampleIndex, bool includeCurrent) const
{
    const BeatGridPosition position = GetPositionAtSample(sampleIndex);
    const CompiledSegment& segment = m_Segments[position.SegmentIndex];
    const float64 beatsPerBarF = static_cast<float64>(segment.Meter.BeatsPerBar);
    const float64 beatsInSegment = std::max(0.0, position.TotalBeats - segment.StartBeat);
    const float64 barIndexFloat = beatsInSegment / beatsPerBarF;
    const float64 nearestBar = std::round(barIndexFloat);
    const float64 nearestBarBeat = segment.StartBeat + nearestBar * beatsPerBarF;

    if (includeCurrent && BeatToSample(nearestBarBeat) == sampleIndex)
        return sampleIndex;

    const float64 targetBarIndex =
        includeCurrent ? std::ceil(barIndexFloat - kBoundaryEpsilon)
                       : std::floor(barIndexFloat + kBoundaryEpsilon) + 1.0;
    float64 targetBeat = segment.StartBeat + targetBarIndex * beatsPerBarF;

    // A meter change starts a new bar at the next segment boundary.
    if (position.SegmentIndex + 1u < m_Segments.size())
    {
        const float64 nextSegmentBeat = m_Segments[position.SegmentIndex + 1u].StartBeat;
        if (targetBeat > nextSegmentBeat - kBoundaryEpsilon)
            targetBeat = nextSegmentBeat;
    }

    uint64 candidateSample = BeatToSample(targetBeat);
    if (!includeCurrent && candidateSample <= sampleIndex)
    {
        const float64 followingBeat = targetBeat + beatsPerBarF;
        candidateSample = BeatToSample(followingBeat);
    }
    return candidateSample;
}

} // namespace GameEngine::Audio
