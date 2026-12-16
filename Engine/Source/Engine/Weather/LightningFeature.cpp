// Adapted from SamG-Coder/solstice (MIT License, Copyright (c) 2026 SamG-Coder).

#include "Engine/Weather/LightningFeature.h"

namespace GameEngine::Engine
{

LightningFeature& LightningFeature::Get()
{
    static LightningFeature instance;
    return instance;
}

void LightningFeature::UpdateWorld(uint64 worldId, float dtSeconds, float stormIntensity01,
                                   const Mathematics::Vector3& cameraPosWS,
                                   float cloudBaseAltitudeY, float groundAltitudeY)
{
    std::vector<ThunderCue> ready;
    ThunderCueSink sink;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        auto [it, inserted] = m_Worlds.try_emplace(worldId);
        if (inserted)
            it->second.Seed(worldId ^ 0x9E3779B97F4A7C15ull);
        it->second.Update(dtSeconds, stormIntensity01, cameraPosWS, cloudBaseAltitudeY, groundAltitudeY);
        if (m_ThunderSink)
        {
            ready = it->second.ConsumeReadyThunderCues();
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
    auto [it, inserted] = m_Worlds.try_emplace(worldId);
    if (inserted)
        it->second.Seed(worldId ^ 0x9E3779B97F4A7C15ull);
    it->second.TriggerStrike(kind, cameraPosWS, cloudBaseAltitudeY, groundAltitudeY);
    it->second.Update(0.005f, 0.0f, cameraPosWS, cloudBaseAltitudeY, groundAltitudeY);
}

ActiveWorldLightning LightningFeature::GetActiveState(uint64 worldId) const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    const auto it = m_Worlds.find(worldId);
    if (it == m_Worlds.end())
        return {};
    ActiveWorldLightning out{};
    out.Flash = it->second.GetFlashState();
    out.Segments = it->second.GetActiveBoltSegments();
    return out;
}

ActiveWorldLightningGpu LightningFeature::PackActiveSegmentsForGpu(
    uint64 worldId, const Mathematics::Vector3& renderOriginOffsetWS) const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    const auto it = m_Worlds.find(worldId);
    if (it == m_Worlds.end())
        return {};
    const LightningFlashState& flash = it->second.GetFlashState();
    const auto& segments = it->second.GetActiveBoltSegments();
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
    const auto it = m_Worlds.find(worldId);
    return it != m_Worlds.end() && it->second.GetFlashState().HoldExposure;
}

std::vector<ThunderCue> LightningFeature::ConsumeReadyThunderCues(uint64 worldId)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    const auto it = m_Worlds.find(worldId);
    if (it == m_Worlds.end())
        return {};
    return it->second.ConsumeReadyThunderCues();
}

void LightningFeature::SetThunderCueSink(ThunderCueSink sink)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_ThunderSink = std::move(sink);
}

void LightningFeature::ClearWorld(uint64 worldId)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_Worlds.erase(worldId);
}

void LightningFeature::ClearAll()
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_Worlds.clear();
    m_ThunderSink = {};
}

} // namespace GameEngine::Engine
