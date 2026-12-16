// Adapted from SamG-Coder/solstice (MIT License, Copyright (c) 2026 SamG-Coder).
// Poisson thunderstorm strike scheduler, Rakov & Uman multi-stroke return waveform,
// fractal branching bolt geometry, and 343 m/s acoustic thunder queue.

#include "Engine/Weather/LightningSystem.h"

#include "Mathematics/Interpolation.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Engine
{
namespace
{
constexpr float kTau = 6.28318530718f;
constexpr float kToGroundProbability = 0.35f;
constexpr float kStrokeRiseSeconds = 0.004f;
constexpr float kStrokeDecaySeconds = 0.045f;
constexpr float kContinuingDecaySeconds = 0.25f;
constexpr float kContinuingShare = 0.18f;
constexpr float kGroundFlashLuxAt2Km = 600.0f;
constexpr float kCloudFlashLuxAt2Km = 250.0f;
constexpr float kBrightestLux = 8000.0f;
constexpr float kLongestFlashSeconds = 1.5f;
constexpr float kReferenceDistanceMeters = 2000.0f;
constexpr float kMaxStrikesPerMinuteAtFullStorm = 8.0f;
} // namespace

void LightningSystem::Seed(uint64 seed)
{
    m_RngState = seed != 0ull ? seed : Hashing::kGoldenRatio64;
}

float LightningSystem::NextRandom01()
{
    const uint64 z = Hashing::SplitMix64(m_RngState);
    m_RngState += Hashing::kGoldenRatio64;
    return static_cast<float>(z >> Hashing::kUnitDrawDiscardedBits) * Hashing::kUnitDrawScale;
}

float LightningSystem::EvaluateStrikeEnvelope(const ActiveStrike& strike) const
{
    if (strike.AgeSeconds < 0.0f || strike.AgeSeconds > kLongestFlashSeconds)
        return 0.0f;

    float amplitude = 0.0f;
    float lastStrokeStart = 0.0f;
    for (const Stroke& stroke : strike.Strokes)
    {
        lastStrokeStart = std::max(lastStrokeStart, stroke.StartSeconds);
        const float dt = strike.AgeSeconds - stroke.StartSeconds;
        if (dt < 0.0f)
            continue;
        const float rise = dt < kStrokeRiseSeconds ? (dt / kStrokeRiseSeconds) : 1.0f;
        const float decay = std::exp(-std::max(0.0f, dt - kStrokeRiseSeconds) / kStrokeDecaySeconds);
        amplitude += stroke.PeakAmplitude * rise * decay;
    }

    if (strike.HasContinuingCurrent && strike.AgeSeconds >= lastStrokeStart)
    {
        const float dt = strike.AgeSeconds - lastStrokeStart;
        amplitude += kContinuingShare * std::exp(-dt / kContinuingDecaySeconds);
    }

    return std::min(amplitude, 1.25f);
}

void LightningSystem::EmitBoltChannel(const Mathematics::Vector3& start, const Mathematics::Vector3& end,
                                      float width, float brightness, int subdivisions, int branchDepth,
                                      std::vector<LightningSegment>& outSegments)
{
    if (outSegments.size() >= kMaxLightningSegments)
        return;

    std::vector<Mathematics::Vector3> points;
    points.reserve(static_cast<size_t>(1 << std::clamp(subdivisions, 0, 5)) + 1u);
    points.push_back(start);
    points.push_back(end);

    const float channelLength = (end - start).Length();
    float jitter = std::max(channelLength * 0.14f, 4.0f);
    for (int level = 0; level < subdivisions; ++level)
    {
        std::vector<Mathematics::Vector3> refined;
        refined.reserve(points.size() * 2u);
        for (size_t i = 0; i + 1u < points.size(); ++i)
        {
            const Mathematics::Vector3& a = points[i];
            const Mathematics::Vector3& b = points[i + 1u];
            const Mathematics::Vector3 mid =
                (a + b) * 0.5f +
                Mathematics::Vector3((NextRandom01() - 0.5f) * 2.0f * jitter,
                                     (NextRandom01() - 0.5f) * 0.45f * jitter,
                                     (NextRandom01() - 0.5f) * 2.0f * jitter);
            refined.push_back(a);
            refined.push_back(mid);
        }
        refined.push_back(points.back());
        points.swap(refined);
        jitter *= 0.52f;
    }

    for (size_t i = 0; i + 1u < points.size() && outSegments.size() < kMaxLightningSegments; ++i)
        outSegments.push_back(LightningSegment{points[i], points[i + 1u], width, brightness});

    if (branchDepth <= 0 || points.size() < 4u)
        return;

    for (size_t i = 1u; i + 2u < points.size() && outSegments.size() < kMaxLightningSegments; ++i)
    {
        if (NextRandom01() > 0.32f)
            continue;
        const Mathematics::Vector3 branchStart = points[i];
        const float drop = std::max((branchStart.y - end.y) * (0.28f + 0.35f * NextRandom01()), 30.0f);
        const float angle = NextRandom01() * kTau;
        const float reach = drop * (0.45f + 0.4f * NextRandom01());
        const Mathematics::Vector3 branchEnd(
            branchStart.x + std::cos(angle) * reach,
            std::max(end.y + 5.0f, branchStart.y - drop),
            branchStart.z + std::sin(angle) * reach);
        EmitBoltChannel(branchStart, branchEnd, width * 0.58f, brightness * 0.55f,
                        std::max(1, subdivisions - 1), branchDepth - 1, outSegments);
    }
}

void LightningSystem::BuildBoltSegments(const Mathematics::Vector3& top, const Mathematics::Vector3& ground,
                                        std::vector<LightningSegment>& outSegments)
{
    outSegments.clear();
    EmitBoltChannel(top, ground, /*width=*/1.6f, /*brightness=*/1.0f,
                    /*subdivisions=*/4, /*branchDepth=*/2, outSegments);
}

void LightningSystem::TriggerStrike(LightningKind kind, const Mathematics::Vector3& cameraPosWS,
                                    float cloudBaseAltitudeY, float groundAltitudeY)
{
    const float u = NextRandom01();
    const float distance =
        kNearestStrikeMeters + std::sqrt(u) * (kFarthestStrikeMeters - kNearestStrikeMeters);
    const float angle = NextRandom01() * kTau;

    const float cloudY = std::max(cloudBaseAltitudeY, groundAltitudeY + 150.0f);
    const Mathematics::Vector3 origin(
        cameraPosWS.x + std::cos(angle) * distance,
        cloudY,
        cameraPosWS.z + std::sin(angle) * distance);

    ActiveStrike strike{};
    strike.Kind = kind;
    strike.CloudOriginWS = origin;
    strike.DistanceMeters = distance;
    strike.AgeSeconds = 0.0f;

    const float distFactor = kReferenceDistanceMeters / std::max(distance, kNearestStrikeMeters * 0.5f);
    const float baseLux = (kind == LightningKind::ToGround ? kGroundFlashLuxAt2Km : kCloudFlashLuxAt2Km) *
                          distFactor * distFactor;
    strike.BaseIlluminanceLux = std::min(baseLux, kBrightestLux);

    const int strokeCount = (kind == LightningKind::ToGround)
                                ? (3 + static_cast<int>(NextRandom01() * 3.0f))
                                : (1 + static_cast<int>(NextRandom01() * 2.0f));
    float cursor = 0.0f;
    for (int i = 0; i < strokeCount; ++i)
    {
        const float peak = (i == 0) ? 1.0f : (0.45f + 0.45f * NextRandom01());
        strike.Strokes.push_back(Stroke{cursor, peak});
        cursor += (kind == LightningKind::ToGround) ? (0.025f + 0.05f * NextRandom01())
                                                    : (0.06f + 0.09f * NextRandom01());
    }
    strike.HasContinuingCurrent = (kind == LightningKind::ToGround) && (NextRandom01() < 0.65f);

    Mathematics::Vector3 groundHit = origin + Mathematics::Vector3(0.0f, -200.0f, 0.0f);
    if (kind == LightningKind::ToGround)
    {
        groundHit = Mathematics::Vector3(origin.x + (NextRandom01() - 0.5f) * 80.0f,
                                         groundAltitudeY,
                                         origin.z + (NextRandom01() - 0.5f) * 80.0f);
        BuildBoltSegments(origin, groundHit, strike.Bolt);
    }
    strike.GroundTargetWS = groundHit;

    m_Strikes.push_back(std::move(strike));

    PendingThunder cue{};
    cue.DelayRemainingSeconds = distance / kSpeedOfSoundMps;
    cue.DistanceMeters = distance;
    cue.PeakAmplitude = std::clamp(1500.0f / std::max(distance, 300.0f), 0.08f, 1.0f);
    cue.LowpassCutoffHz = std::clamp(2400.0f * std::exp(-distance / 3200.0f), 180.0f, 2400.0f);
    m_PendingThunder.push_back(cue);
}

void LightningSystem::Update(float dtSeconds, float stormIntensity01, const Mathematics::Vector3& cameraPosWS,
                             float cloudBaseAltitudeY, float groundAltitudeY)
{
    const float dt = std::max(0.0f, dtSeconds);
    const float storm = Math::Clamp01(stormIntensity01);

    if (dt > 0.0f)
    {
        for (PendingThunder& cue : m_PendingThunder)
            cue.DelayRemainingSeconds -= dt;

        for (ActiveStrike& strike : m_Strikes)
            strike.AgeSeconds += dt;

        std::erase_if(m_Strikes, [](const ActiveStrike& s) { return s.AgeSeconds > kLongestFlashSeconds; });

        if (storm > 0.01f)
        {
            const float ratePerSecond = (storm * storm * kMaxStrikesPerMinuteAtFullStorm) / 60.0f;
            const float strikeProbability = 1.0f - std::exp(-ratePerSecond * dt);
            if (NextRandom01() < strikeProbability)
            {
                const LightningKind kind =
                    NextRandom01() < kToGroundProbability ? LightningKind::ToGround : LightningKind::InCloud;
                TriggerStrike(kind, cameraPosWS, cloudBaseAltitudeY, groundAltitudeY);
            }
        }
    }

    m_FlashState = {};
    m_ActiveSegments.clear();

    float strongestLux = 0.0f;
    for (const ActiveStrike& strike : m_Strikes)
    {
        const float env = EvaluateStrikeEnvelope(strike);
        const float lux = strike.BaseIlluminanceLux * env;
        if (lux > 1.0f)
        {
            m_FlashState.Active = true;
            m_FlashState.HoldExposure = true;
            m_FlashState.IlluminanceLux += lux;
            if (lux >= strongestLux)
            {
                strongestLux = lux;
                m_FlashState.Kind = strike.Kind;
                m_FlashState.CloudOriginWS = strike.CloudOriginWS;
                m_FlashState.GroundTargetWS = strike.GroundTargetWS;
                m_FlashState.DistanceMeters = strike.DistanceMeters;
            }
        }

        if (strike.Kind == LightningKind::ToGround && env > 0.02f)
        {
            for (const LightningSegment& seg : strike.Bolt)
            {
                if (m_ActiveSegments.size() >= kMaxLightningSegments)
                    break;
                LightningSegment scaled = seg;
                scaled.Brightness *= env;
                m_ActiveSegments.push_back(scaled);
            }
        }
    }
    m_FlashState.IlluminanceLux = std::min(m_FlashState.IlluminanceLux, kBrightestLux);
}

std::vector<ThunderCue> LightningSystem::ConsumeReadyThunderCues()
{
    std::vector<ThunderCue> ready;
    auto it = std::remove_if(m_PendingThunder.begin(), m_PendingThunder.end(),
                             [&ready](const PendingThunder& p)
                             {
                                 if (p.DelayRemainingSeconds <= 0.0f)
                                 {
                                     ready.push_back(ThunderCue{
                                         std::max(0.0f, p.DelayRemainingSeconds),
                                         p.DistanceMeters,
                                         p.PeakAmplitude,
                                         p.LowpassCutoffHz,
                                     });
                                     return true;
                                 }
                                 return false;
                             });
    m_PendingThunder.erase(it, m_PendingThunder.end());
    return ready;
}

size_t LightningSystem::PackSegmentsForGpu(const std::vector<LightningSegment>& segments,
                                            LightningSegmentGPU* outGpu, size_t maxCount)
{
    if (!outGpu || maxCount == 0u)
        return 0u;
    const size_t count = std::min({segments.size(), maxCount, static_cast<size_t>(kMaxLightningSegments)});
    for (size_t i = 0; i < count; ++i)
    {
        outGpu[i] = LightningSegmentGPU{
            segments[i].A.x, segments[i].A.y, segments[i].A.z, segments[i].Width,
            segments[i].B.x, segments[i].B.y, segments[i].B.z, segments[i].Brightness,
        };
    }
    return count;
}

} // namespace GameEngine::Engine
