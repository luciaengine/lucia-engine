#pragma once

#include "Mathematics/Vector2.h"
#include "Types/Types.h"

#include <span>

namespace GameEngine::Ocean
{

// Analytic Kelvin 19.47-degree ship wake + turbulent stern wash generator.
struct VesselWashSource
{
    Mathematics::Vector2 PositionXZ{0.0f, 0.0f}; // Vessel center in XZ
    Mathematics::Vector2 HeadingXZ{0.0f, 1.0f};  // Forward travel unit vector in XZ
    float32 SpeedMps = 8.0f;
    float32 BeamMeters = 3.0f;
    float32 LengthMeters = 12.0f;
    float32 WakeDecayDistanceMeters = 80.0f;
    bool Active = true;
};

struct VesselWashSample
{
    float32 HeightOffsetMeters = 0.0f;
    float32 FoamIntensity = 0.0f; // [0, 1]
    Mathematics::Vector2 VelocityOffsetXZ{0.0f, 0.0f};
};

/// Evaluates Kelvin wedge wave displacement, stern foam intensity, and surface velocity wash at `samplePosXZ`.
VesselWashSample EvaluateVesselWash(const VesselWashSource& vessel,
                                    const Mathematics::Vector2& samplePosXZ,
                                    float32 timeSeconds = 0.0f);

/// Combines wash contributions from multiple moving vessels.
VesselWashSample EvaluateCombinedVesselWash(std::span<const VesselWashSource> vessels,
                                            const Mathematics::Vector2& samplePosXZ,
                                            float32 timeSeconds = 0.0f);

} // namespace GameEngine::Ocean
