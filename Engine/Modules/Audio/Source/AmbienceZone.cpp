#include "Audio/AmbienceZone.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Audio
{

float32 AmbienceZone::ComputeWeight(const Mathematics::Vector3& listenerPosition) const
{
    if (!Enabled)
        return 0.0f;

    if (Shape == AmbienceZoneShape::Sphere)
    {
        const float32 dist = (listenerPosition - Center).Length();
        if (dist <= InnerRadius)
            return 1.0f;
        if (dist >= OuterRadius || OuterRadius <= InnerRadius)
            return 0.0f;
        return 1.0f - (dist - InnerRadius) / (OuterRadius - InnerRadius);
    }

    const float32 dx = std::max(0.0f, std::fabs(listenerPosition.x - Center.x) - BoxHalfExtents.x);
    const float32 dy = std::max(0.0f, std::fabs(listenerPosition.y - Center.y) - BoxHalfExtents.y);
    const float32 dz = std::max(0.0f, std::fabs(listenerPosition.z - Center.z) - BoxHalfExtents.z);
    const float32 outsideDist = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (outsideDist <= 0.0f)
        return 1.0f;
    if (FadeDistance <= 1e-4f || outsideDist >= FadeDistance)
        return 0.0f;
    return 1.0f - outsideDist / FadeDistance;
}

void AmbienceZoneManager::AddOrUpdateZone(const AmbienceZone& zone)
{
    for (auto& existing : m_Zones)
    {
        if (existing.Id == zone.Id)
        {
            existing = zone;
            return;
        }
    }
    m_Zones.push_back(zone);
}

bool AmbienceZoneManager::RemoveZone(uint32 id)
{
    const size_t before = m_Zones.size();
    std::erase_if(m_Zones, [id](const AmbienceZone& z) { return z.Id == id; });
    return m_Zones.size() != before;
}

void AmbienceZoneManager::Clear()
{
    m_Zones.clear();
}

AmbienceBlendState AmbienceZoneManager::Evaluate(const Mathematics::Vector3& listenerPosition,
                                                 const FlatMap<uint32, float32>* losAttenuationByZone) const
{
    AmbienceBlendState out{};
    struct WeightedZone
    {
        const AmbienceZone* Zone = nullptr;
        float32 Weight = 0.0f;
    };
    std::vector<WeightedZone> active;
    for (const auto& z : m_Zones)
    {
        float32 w = z.ComputeWeight(listenerPosition);
        if (z.CheckLineOfSight && losAttenuationByZone)
        {
            if (const float32* att = losAttenuationByZone->Find(z.Id))
                w *= Math::Clamp01(*att);
        }
        if (w > 1e-4f)
            active.push_back(WeightedZone{&z, w});
    }

    std::sort(active.begin(), active.end(), [](const WeightedZone& a, const WeightedZone& b) {
        return a.Zone->Priority > b.Zone->Priority;
    });

    float32 remaining = 1.0f;
    for (const auto& entry : active)
    {
        if (remaining <= 1e-4f)
            break;
        const float32 effective = std::min(entry.Weight, remaining);
        remaining -= effective;

        if (!entry.Zone->MixerSnapshot.empty() && effective > out.DominantWeight)
        {
            out.DominantWeight = effective;
            out.DominantSnapshot = entry.Zone->MixerSnapshot;
        }

        // Accumulate weights by event ID so beds shared by overlapping zones blend smoothly without restarting.
        for (const auto& eventId : entry.Zone->BedEventIds)
        {
            float32& slot = out.EventWeights.GetOrInsert(eventId);
            slot = std::min(1.0f, slot + effective);
        }
    }
    return out;
}

} // namespace GameEngine::Audio
