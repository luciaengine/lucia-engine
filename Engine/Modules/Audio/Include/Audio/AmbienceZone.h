#pragma once

#include "Mathematics/Vector3.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <string>
#include <vector>

namespace GameEngine::Audio
{

enum class AmbienceZoneShape : uint8
{
    Sphere = 0,
    Box,
};

struct AmbienceZone
{
    uint32 Id = 0;
    AmbienceZoneShape Shape = AmbienceZoneShape::Sphere;
    Mathematics::Vector3 Center{};
    float32 InnerRadius = 5.0f;
    float32 OuterRadius = 15.0f;
    Mathematics::Vector3 BoxHalfExtents{5.0f, 5.0f, 5.0f};
    float32 FadeDistance = 4.0f;
    int32 Priority = 0;
    bool Enabled = true;
    bool CheckLineOfSight = false;
    std::string MixerSnapshot;
    std::vector<std::string> BedEventIds;

    float32 ComputeWeight(const Mathematics::Vector3& listenerPosition) const;
};

struct AmbienceBlendState
{
    FlatMap<std::string, float32> EventWeights; // shared events accumulate cleanly without restart
    std::string DominantSnapshot;
    float32 DominantWeight = 0.0f;
};

/// Evaluates overlapping ambience zones by priority and distance, retaining shared beds across transitions.
class AmbienceZoneManager
{
  public:
    void AddOrUpdateZone(const AmbienceZone& zone);
    bool RemoveZone(uint32 id);
    void Clear();
    size_t ZoneCount() const { return m_Zones.size(); }

    AmbienceBlendState Evaluate(const Mathematics::Vector3& listenerPosition,
                                const FlatMap<uint32, float32>* losAttenuationByZone = nullptr) const;

  private:
    std::vector<AmbienceZone> m_Zones;
};

} // namespace GameEngine::Audio
