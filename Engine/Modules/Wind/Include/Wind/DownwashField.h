#pragma once

#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <span>

namespace GameEngine::Wind
{

// Momentum-theory rotor downwash source with axial jet contraction and ground-effect radial wall jet.
struct RotorDownwashSource
{
    Mathematics::Vector3 HubPosition{0.0f, 5.0f, 0.0f};
    Mathematics::Vector3 ThrustAxis{0.0f, -1.0f, 0.0f}; // Downwash direction (normalized on evaluation)
    float32 RotorRadiusMeters = 4.0f;
    float32 InducedVelocityMps = 18.0f;
    float32 GroundY = 0.0f;
    float32 MaxRangeMeters = 25.0f;
    bool Active = true;
};

/// Evaluates aerodynamic downwash air velocity (m/s) at world position `samplePos`.
Mathematics::Vector3 EvaluateRotorDownwashVelocity(const RotorDownwashSource& source,
                                                   const Mathematics::Vector3& samplePos);

/// Sums downwash velocities from multiple active rotors at `samplePos`.
Mathematics::Vector3 EvaluateCombinedDownwashVelocity(std::span<const RotorDownwashSource> sources,
                                                      const Mathematics::Vector3& samplePos);

} // namespace GameEngine::Wind
