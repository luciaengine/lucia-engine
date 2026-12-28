#include "Audio/ReverbZone.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Audio
{
namespace
{

float32 SafeFinite(float32 v, float32 fallback)
{
    return std::isfinite(v) ? v : fallback;
}

} // namespace

float32 ReverbZoneParameters::ComputeEffectiveRoomSize() const
{
    const float32 clampedRoom = Math::Clamp01(SafeFinite(RoomSize, 0.55f));
    const float32 clampedRt60 = std::clamp(SafeFinite(Rt60Seconds, 0.8f), 0.05f, 12.0f);
    const float32 clampedDecay = std::clamp(SafeFinite(DecayScale, 1.0f), 0.1f, 3.0f);
    const float32 rt60Norm = Math::Clamp01(((clampedRt60 * clampedDecay) - 0.1f) / 4.9f);
    return Math::Clamp01(0.5f * clampedRoom + 0.5f * rt60Norm);
}

ReverbZoneParameters ReverbZoneParameters::Lerp(const ReverbZoneParameters& a,
                                                const ReverbZoneParameters& b,
                                                float32 t)
{
    const float32 u = Math::Clamp01(t);
    ReverbZoneParameters out{};
    out.RoomSize = Math::Lerp(a.RoomSize, b.RoomSize, u);
    out.Damping = Math::Lerp(a.Damping, b.Damping, u);
    out.WetMix = Math::Lerp(a.WetMix, b.WetMix, u);
    out.Rt60Seconds = Math::Lerp(a.Rt60Seconds, b.Rt60Seconds, u);
    out.DecayScale = Math::Lerp(a.DecayScale, b.DecayScale, u);
    return out;
}

float32 ReverbZone::ComputeWeight(const Mathematics::Vector3& listenerPosition) const
{
    if (!Enabled)
        return 0.0f;

    if (Shape == ReverbZoneShape::Sphere)
    {
        const float32 inner = std::max(0.0f, SafeFinite(InnerRadius, 0.0f));
        const float32 outer = std::max(inner, SafeFinite(OuterRadius, inner));
        const float32 dist = (listenerPosition - Center).Length();
        if (dist <= inner)
            return 1.0f;
        if (outer <= inner || dist >= outer)
            return 0.0f;
        return Math::SmoothStep(outer, inner, dist);
    }

    const float32 hx = std::max(0.0f, SafeFinite(BoxHalfExtents.x, 0.0f));
    const float32 hy = std::max(0.0f, SafeFinite(BoxHalfExtents.y, 0.0f));
    const float32 hz = std::max(0.0f, SafeFinite(BoxHalfExtents.z, 0.0f));
    const float32 dx = std::max(0.0f, std::fabs(listenerPosition.x - Center.x) - hx);
    const float32 dy = std::max(0.0f, std::fabs(listenerPosition.y - Center.y) - hy);
    const float32 dz = std::max(0.0f, std::fabs(listenerPosition.z - Center.z) - hz);
    const float32 outsideDist = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (outsideDist <= 0.0f)
        return 1.0f;
    const float32 fade = std::max(0.0f, SafeFinite(BoxFadeDistance, 0.0f));
    if (fade <= 0.0f || outsideDist >= fade)
        return 0.0f;
    return 1.0f - Math::SmoothStep(0.0f, fade, outsideDist);
}

void ReverbZoneManager::AddOrUpdateZone(const ReverbZone& zone)
{
    for (ReverbZone& existing : m_Zones)
    {
        if (existing.Id == zone.Id)
        {
            existing = zone;
            return;
        }
    }
    m_Zones.push_back(zone);
}

bool ReverbZoneManager::RemoveZone(uint32 id)
{
    const auto it = std::find_if(m_Zones.begin(), m_Zones.end(),
                                 [id](const ReverbZone& z) { return z.Id == id; });
    if (it == m_Zones.end())
        return false;
    m_Zones.erase(it);
    return true;
}

const ReverbZone* ReverbZoneManager::FindZone(uint32 id) const
{
    for (const ReverbZone& z : m_Zones)
    {
        if (z.Id == id)
            return &z;
    }
    return nullptr;
}

void ReverbZoneManager::Clear()
{
    m_Zones.clear();
}

ReverbZoneParameters ReverbZoneManager::Evaluate(
    const Mathematics::Vector3& listenerPosition,
    const ReverbZoneParameters& baseParameters) const
{
    struct ActiveZone
    {
        int32 Priority = 0;
        float32 Weight = 0.0f;
        ReverbZoneParameters Parameters{};
    };

    std::vector<ActiveZone> active;
    active.reserve(m_Zones.size());
    for (const ReverbZone& zone : m_Zones)
    {
        const float32 w = zone.ComputeWeight(listenerPosition);
        if (w > 1.0e-5f)
            active.push_back(ActiveZone{zone.Priority, w, zone.Parameters});
    }

    if (active.empty())
        return baseParameters;

    std::sort(active.begin(), active.end(),
              [](const ActiveZone& a, const ActiveZone& b) { return a.Priority < b.Priority; });

    ReverbZoneParameters result = baseParameters;
    size_t i = 0u;
    while (i < active.size())
    {
        const int32 bandPriority = active[i].Priority;
        float32 weightSum = 0.0f;
        float32 roomSum = 0.0f;
        float32 dampSum = 0.0f;
        float32 wetSum = 0.0f;
        float32 rt60Sum = 0.0f;
        float32 decaySum = 0.0f;

        while (i < active.size() && active[i].Priority == bandPriority)
        {
            const float32 w = active[i].Weight;
            const ReverbZoneParameters& p = active[i].Parameters;
            weightSum += w;
            roomSum += w * p.RoomSize;
            dampSum += w * p.Damping;
            wetSum += w * p.WetMix;
            rt60Sum += w * p.Rt60Seconds;
            decaySum += w * p.DecayScale;
            ++i;
        }

        const float32 invWeight = 1.0f / weightSum;
        const ReverbZoneParameters bandAvg{
            roomSum * invWeight,
            dampSum * invWeight,
            wetSum * invWeight,
            rt60Sum * invWeight,
            decaySum * invWeight,
        };
        result = ReverbZoneParameters::Lerp(result, bandAvg, Math::Clamp01(weightSum));
    }

    result.RoomSize = Math::Clamp01(SafeFinite(result.RoomSize, 0.55f));
    result.Damping = std::clamp(SafeFinite(result.Damping, 0.35f), 0.0f, 0.95f);
    result.WetMix = Math::Clamp01(SafeFinite(result.WetMix, 0.0f));
    result.Rt60Seconds = std::clamp(SafeFinite(result.Rt60Seconds, 0.8f), 0.05f, 12.0f);
    result.DecayScale = std::clamp(SafeFinite(result.DecayScale, 1.0f), 0.1f, 3.0f);
    return result;
}

} // namespace GameEngine::Audio
