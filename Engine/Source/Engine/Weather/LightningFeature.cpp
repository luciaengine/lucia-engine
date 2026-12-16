// Adapted from SamG-Coder/solstice (MIT License, Copyright (c) 2026 SamG-Coder).

#include "Engine/Weather/LightningFeature.h"

#include "Types/Fnv1a.h"

namespace GameEngine::Engine
{

LightningFeature& LightningFeature::Get()
{
    static LightningFeature instance;
    return instance;
}

LightningSystem& LightningFeature::EnsureWorldLocked(uint64 worldId)
{
    if (LightningSystem* existing = m_Worlds.Find(worldId))
        return *existing;
    LightningSystem& system = m_Worlds.GetOrInsert(worldId);
    system.Seed(worldId ^ Hashing::kGoldenRatio64);
    return system;
}

void LightningFeature::UpdateWorld(uint64 worldId, float dtSeconds, float stormIntensity01,
                                   const Mathematics::Vector3& cameraPosWS,
                                   float cloudBaseAltitudeY, float groundAltitudeY)
{
    std::vector<ThunderCue> ready;
    ThunderCueSink sink;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        LightningSystem& system = EnsureWorldLocked(worldId);
        system.Update(dtSeconds, stormIntensity01, cameraPosWS, cloudBaseAltitudeY, groundAltitudeY);
        if (m_ThunderSink)
        {
            ready = system.ConsumeReadyThunderCues();
            sink = m_ThunderSink;
        }
    }
    if (sink && !ready.empty())
    {
        for (const ThunderCue& cue : ready)
            sink(worldId, cue);
    }
}

void LightningFeature::TriggerStrike(uint64 worldId, LightningKind kind,
                                     const Mathematics::Vector3& cameraPosWS,
                                     float cloudBaseAltitudeY, float groundAltitudeY)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    LightningSystem& system = EnsureWorldLocked(worldId);
    system.TriggerStrike(kind, cameraPosWS, cloudBaseAltitudeY, groundAltitudeY);
    system.Update(0.005f, 0.0f, cameraPosWS, cloudBaseAltitudeY, groundAltitudeY);
}

ActiveWorldLightning LightningFeature::GetActiveState(uint64 worldId) const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    const LightningSystem* system = m_Worlds.Find(worldId);
    if (!system)
        return {};
    ActiveWorldLightning out{};
    out.Flash = system->GetFlashState();
    out.Segments = system->GetActiveBoltSegments();
    return out;
}

ActiveWorldLightningGpu LightningFeature::PackActiveSegmentsForGpu(
    uint64 worldId, const Mathematics::Vector3& renderOriginOffsetWS) const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    const LightningSystem* system = m_Worlds.Find(worldId);
    if (!system)
        return {};
    const LightningFlashState& flash = system->GetFlashState();
    const auto& segments = system->GetActiveBoltSegments();
    if (!flash.Active || segments.empty())
        return {};

    ActiveWorldLightningGpu out{};
    out.Flash = flash;
    std::vector<LightningSegment> rebased;
    rebased.reserve(segments.size());
    for (LightningSegment seg : segments)
    {
        seg.A = seg.A - renderOriginOffsetWS;
        seg.B = seg.B - renderOriginOffsetWS;
        rebased.push_back(seg);
    }
    out.Segments.resize(std::min<size_t>(rebased.size(), kMaxLightningSegments));
    const size_t written =
        LightningSystem::PackSegmentsForGpu(rebased, out.Segments.data(), out.Segments.size());
    out.Segments.resize(written);
    return out;
}

bool LightningFeature::IsExposureHoldActive(uint64 worldId) const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    const LightningSystem* system = m_Worlds.Find(worldId);
    return system && system->GetFlashState().HoldExposure;
}

std::vector<ThunderCue> LightningFeature::ConsumeReadyThunderCues(uint64 worldId)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    LightningSystem* system = m_Worlds.Find(worldId);
    if (!system)
        return {};
    return system->ConsumeReadyThunderCues();
}

void LightningFeature::SetThunderCueSink(ThunderCueSink sink)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_ThunderSink = std::move(sink);
}

void LightningFeature::ClearWorld(uint64 worldId)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_Worlds.Erase(worldId);
}

void LightningFeature::ClearAll()
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_Worlds.Clear();
    m_ThunderSink = {};
}

} // namespace GameEngine::Engine
