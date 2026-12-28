#pragma once

#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <vector>

namespace GameEngine::Audio
{

/// Volume shape of a spatial reverb zone.
enum class ReverbZoneShape : uint8
{
    Sphere = 0,
    Box,
};

/// Acoustic reverb characteristics blended across active spatial reverb zones.
struct ReverbZoneParameters
{
    float32 RoomSize = 0.55f;
    float32 Damping = 0.35f;
    float32 WetMix = 0.0f;
    float32 Rt60Seconds = 0.8f;
    float32 DecayScale = 1.0f;

    /// Returns room size modulated by RT60 and DecayScale for driving ReverbProcessor.
    float32 ComputeEffectiveRoomSize() const;

    static ReverbZoneParameters Lerp(const ReverbZoneParameters& a,
                                     const ReverbZoneParameters& b,
                                     float32 t);
};

/// Spatial volume defining localized room reverb with smooth distance fade and priority override.
struct ReverbZone
{
    uint32 Id = 0u;
    ReverbZoneShape Shape = ReverbZoneShape::Sphere;
    Mathematics::Vector3 Center{};
    float32 InnerRadius = 5.0f;
    float32 OuterRadius = 15.0f;
    Mathematics::Vector3 BoxHalfExtents{5.0f, 5.0f, 5.0f};
    float32 BoxFadeDistance = 4.0f;
    int32 Priority = 0;
    ReverbZoneParameters Parameters{};
    bool Enabled = true;

    /// Returns blend weight in [0, 1] for a listener at `listenerPosition`.
    float32 ComputeWeight(const Mathematics::Vector3& listenerPosition) const;
};

/// Tracks spatial reverb zones and evaluates priority-banded distance-blended reverb parameters.
class ReverbZoneManager
{
  public:
    void AddOrUpdateZone(const ReverbZone& zone);
    bool RemoveZone(uint32 id);
    const ReverbZone* FindZone(uint32 id) const;
    void Clear();

    size_t ZoneCount() const { return m_Zones.size(); }
    bool Empty() const { return m_Zones.empty(); }

    /// Evaluates blended reverb parameters at `listenerPosition`, starting from `baseParameters`.
    /// Equal-priority overlapping zones are weight-averaged; higher-priority bands override lower
    /// bands proportionally to their summed weight (clamped to 1).
    ReverbZoneParameters Evaluate(const Mathematics::Vector3& listenerPosition,
                                  const ReverbZoneParameters& baseParameters = {}) const;

  private:
    std::vector<ReverbZone> m_Zones;
};

} // namespace GameEngine::Audio
