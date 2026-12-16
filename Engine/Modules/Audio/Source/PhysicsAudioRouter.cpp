// Physics contact audio router adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#include "Audio/PhysicsAudioRouter.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Audio
{
namespace
{

float32 DistanceSq(const Mathematics::Vector3& a, const Mathematics::Vector3& b)
{
    const float32 dx = a.x - b.x;
    const float32 dy = a.y - b.y;
    const float32 dz = a.z - b.z;
    return dx * dx + dy * dy + dz * dz;
}

float32 ReducedMass(float32 massA, float32 massB)
{
    if (massA > 0.0f && massB > 0.0f)
        return (massA * massB) / (massA + massB);
    return std::max(massA, massB);
}

float32 MassLoudnessFactor(float32 mass)
{
    return 0.55f + 0.45f * std::clamp(std::log2(1.0f + std::max(0.0f, mass)) / 6.0f, 0.0f, 1.0f);
}

float32 SidePitch(float32 basePitch, float32 sideMass)
{
    return basePitch *
           std::clamp(1.3f - 0.08f * std::log2(1.0f + std::max(0.0f, sideMass)), 0.7f, 1.5f);
}

} // namespace

PhysicsAudioRouter::PhysicsAudioRouter(const PhysicsAudioConfig& config) : m_Config(config) {}

void PhysicsAudioRouter::Reset()
{
    m_TimeSeconds = 0.0;
    m_LastImpactByPair.Clear();
    m_Loops.Clear();
}

std::vector<PhysicsAudioCommand> PhysicsAudioRouter::Step(
    float32 dtSeconds, const Mathematics::Vector3& listenerPosition,
    std::span<const PhysicsImpactEvent> impacts,
    std::span<const PhysicsContactMotionEvent> motions)
{
    m_TimeSeconds += std::max(0.0f, dtSeconds);
    const float32 maxDistSq = m_Config.MaxDistance * m_Config.MaxDistance;
    std::vector<PhysicsAudioCommand> commands;

    // 1. Impacts: filter by speed, distance, cooldown; keep top-N loudest.
    struct ScoredImpact
    {
        float32 Loudness = 0.0f;
        const PhysicsImpactEvent* Event = nullptr;
    };
    std::vector<ScoredImpact> candidates;
    candidates.reserve(impacts.size());

    for (const PhysicsImpactEvent& ev : impacts)
    {
        if (ev.RelativeSpeed < m_Config.MinImpactSpeed)
            continue;
        if (DistanceSq(ev.Position, listenerPosition) > maxDistSq)
            continue;
        if (const float64* last = m_LastImpactByPair.Find(ev.ContactPairId);
            last != nullptr && (m_TimeSeconds - *last) < m_Config.PairCooldownSeconds)
        {
            continue;
        }
        const float32 hitMass = ReducedMass(ev.MassA, ev.MassB);
        const float32 loudness =
            std::clamp((ev.RelativeSpeed - m_Config.MinImpactSpeed) / 5.0f, 0.0f, 1.3f) *
            MassLoudnessFactor(hitMass);
        if (loudness > 0.001f)
            candidates.push_back(ScoredImpact{loudness, &ev});
    }

    if (candidates.size() > m_Config.MaxImpactsPerFrame)
    {
        std::partial_sort(candidates.begin(),
                          candidates.begin() + m_Config.MaxImpactsPerFrame, candidates.end(),
                          [](const ScoredImpact& a, const ScoredImpact& b) {
                              return a.Loudness > b.Loudness;
                          });
        candidates.resize(m_Config.MaxImpactsPerFrame);
    }

    for (const ScoredImpact& item : candidates)
    {
        const PhysicsImpactEvent& ev = *item.Event;
        m_LastImpactByPair.InsertOrAssign(ev.ContactPairId, m_TimeSeconds);

        PhysicsAudioCommand cmdA;
        cmdA.Kind = PhysicsAudioKind::Impact;
        cmdA.Position = ev.Position;
        cmdA.Gain = item.Loudness * ev.SurfaceA.Gain *
                    (0.25f + 0.75f * std::clamp(ev.SurfaceB.Hardness, 0.0f, 1.0f));
        cmdA.Pitch = SidePitch(ev.SurfaceA.Pitch, ev.MassA);
        cmdA.Surface = ev.SurfaceA;
        commands.push_back(std::move(cmdA));

        PhysicsAudioCommand cmdB;
        cmdB.Kind = PhysicsAudioKind::Impact;
        cmdB.Position = ev.Position;
        cmdB.Gain = item.Loudness * ev.SurfaceB.Gain *
                    (0.25f + 0.75f * std::clamp(ev.SurfaceA.Hardness, 0.0f, 1.0f));
        cmdB.Pitch = SidePitch(ev.SurfaceB.Pitch, ev.MassB);
        cmdB.Surface = ev.SurfaceB;
        commands.push_back(std::move(cmdB));
    }

    // 2. Continuous scrape & roll loops with crossfades and fade-outs.
    for (auto& [key, loop] : m_Loops)
        loop.ActiveThisFrame = false;

    for (const PhysicsContactMotionEvent& m : motions)
    {
        if (DistanceSq(m.Position, listenerPosition) > maxDistSq)
            continue;

        const bool isRoll = m.RollSpeed > m_Config.MinMotionSpeed;
        const bool isScrape = !isRoll && m.SlipSpeed >= m_Config.MinMotionSpeed &&
                              m.NormalForce >= m_Config.MinScrapeNormalForce;
        if (!isRoll && !isScrape)
            continue;

        ActiveLoopState* loop = m_Loops.Find(m.ContactId);
        if (loop == nullptr)
        {
            if (m_Loops.Size() >= m_Config.MaxActiveLoops)
                continue;
            loop = &m_Loops.GetOrInsert(m.ContactId);
            loop->Kind = isRoll ? PhysicsAudioKind::Roll : PhysicsAudioKind::Scrape;
        }
        else if (loop->Kind != (isRoll ? PhysicsAudioKind::Roll : PhysicsAudioKind::Scrape))
        {
            loop->Kind = isRoll ? PhysicsAudioKind::Roll : PhysicsAudioKind::Scrape;
            loop->CrossfadeRemaining = m_Config.ModeCrossfadeSeconds;
        }

        const float32 speed = isRoll ? m.RollSpeed : m.SlipSpeed;
        const float32 press =
            isRoll ? 1.0f
                   : std::clamp(std::sqrt(m.NormalForce / std::max(0.1f, m.Mass * 9.81f)),
                                0.3f, 1.5f);
        const float32 level = std::clamp(speed / 4.0f, 0.0f, 1.0f) * press *
                              MassLoudnessFactor(m.Mass);
        const float32 targetGain =
            level * m.SurfaceA.Gain *
            (0.3f + 0.7f * std::clamp(m.SurfaceB.Hardness, 0.0f, 1.0f));

        loop->ActiveThisFrame = true;
        loop->ReleaseRemaining = m_Config.ReleaseFadeSeconds;
        loop->Position = m.Position;
        loop->Surface = m.SurfaceA;
        loop->Pitch = std::clamp(0.7f + 0.15f * speed, 0.7f, 1.6f) * m.SurfaceA.Pitch;

        if (loop->CrossfadeRemaining > 0.0f)
        {
            loop->CrossfadeRemaining = std::max(0.0f, loop->CrossfadeRemaining - dtSeconds);
            const float32 alpha =
                1.0f - (loop->CrossfadeRemaining / std::max(1.0e-4f, m_Config.ModeCrossfadeSeconds));
            loop->CurrentGain = targetGain * alpha;
        }
        else
        {
            loop->CurrentGain = targetGain;
        }
    }

    std::vector<uint64> retiredLoops;
    for (auto& [key, loop] : m_Loops)
    {
        if (loop.ActiveThisFrame)
        {
            PhysicsAudioCommand cmd;
            cmd.Kind = loop.Kind;
            cmd.LoopKey = key;
            cmd.Position = loop.Position;
            cmd.Gain = loop.CurrentGain;
            cmd.Pitch = loop.Pitch;
            cmd.Surface = loop.Surface;
            cmd.StopLoop = false;
            commands.push_back(std::move(cmd));
        }
        else
        {
            loop.ReleaseRemaining = std::max(0.0f, loop.ReleaseRemaining - dtSeconds);
            const float32 fadeScale =
                loop.ReleaseRemaining / std::max(1.0e-4f, m_Config.ReleaseFadeSeconds);
            if (fadeScale <= 0.0f)
            {
                PhysicsAudioCommand stopCmd;
                stopCmd.Kind = loop.Kind;
                stopCmd.LoopKey = key;
                stopCmd.Position = loop.Position;
                stopCmd.Gain = 0.0f;
                stopCmd.StopLoop = true;
                commands.push_back(std::move(stopCmd));
                retiredLoops.push_back(key);
            }
            else
            {
                PhysicsAudioCommand fadeCmd;
                fadeCmd.Kind = loop.Kind;
                fadeCmd.LoopKey = key;
                fadeCmd.Position = loop.Position;
                fadeCmd.Gain = loop.CurrentGain * fadeScale;
                fadeCmd.Pitch = loop.Pitch;
                fadeCmd.Surface = loop.Surface;
                commands.push_back(std::move(fadeCmd));
            }
        }
    }
    for (uint64 key : retiredLoops)
        m_Loops.Erase(key);

    return commands;
}

} // namespace GameEngine::Audio
