#pragma once

#include "Audio/AcousticScene.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <functional>
#include <vector>

namespace GameEngine::Audio
{

inline constexpr float32 kSpeedOfSoundMetersPerSecond = 343.0f;

/// Result of a single caller-supplied acoustic raycast query.
struct AcousticRayHit
{
    bool Hit = false;
    float32 Distance = 0.0f;
    Mathematics::Vector3 Position{};
    Mathematics::Vector3 Normal{0.0f, 1.0f, 0.0f};
    AcousticMaterial Material{};
};

/// Raycast callback invoked by AcousticPropagation with normalized direction.
using AcousticRaycastCallback = std::function<AcousticRayHit(const Mathematics::Vector3& origin,
                                                             const Mathematics::Vector3& direction,
                                                             float32 maxDistance)>;

/// Single early-reflection delay tap estimated from a multi-bounce ray path.
struct EarlyReflectionTap
{
    float32 DelaySeconds = 0.0f;
    float32 PathLengthMeters = 0.0f;
    float32 Gain = 0.0f;
    Mathematics::Vector3 DirectionFromListener{};
    Mathematics::Vector3 BandGain{1.0f, 1.0f, 1.0f};
    uint32 BounceOrder = 1u;
};

/// Tuning parameters for multi-bounce acoustic propagation estimation.
struct PropagationConfig
{
    uint32 RayCount = 48u;
    uint32 MaxBounces = 3u;
    float32 MaxRayDistanceMeters = 40.0f;
    float32 SourceCaptureRadiusMeters = 1.5f;
    uint32 MaxEarlyReflectionTaps = 16u;
    float32 ReflectionOffsetMeters = 0.005f;
    float32 SpeedOfSoundMetersPerSecond = kSpeedOfSoundMetersPerSecond;
};

/// Summary of early reflections, enclosure, and RT60 decay estimated for a listener-source pair.
struct PropagationEstimate
{
    std::vector<EarlyReflectionTap> EarlyReflections;
    float32 EstimatedRt60Seconds = 0.0f;
    float32 MeanFreePathMeters = 0.0f;
    float32 AverageAbsorption = 0.0f;
    float32 EnclosureRatio = 0.0f;
    float32 EarlyEnergy = 0.0f;
    float32 DirectDistanceMeters = 0.0f;
    bool DirectLineOfSight = true;
    float32 EstimatedRoomVolumeCubicMeters = 0.0f;
};

/// Per-band attenuation and apparent direction produced by edge-diffraction over a corner.
struct DiffractionResult
{
    bool IsBlocked = false;
    float32 DirectDistanceMeters = 0.0f;
    float32 DetourDistanceMeters = 0.0f;
    float32 PathDifferenceMeters = 0.0f;
    float32 AttenuationLow = 1.0f;
    float32 AttenuationMid = 1.0f;
    float32 AttenuationHigh = 1.0f;
    float32 BroadbandGain = 1.0f;
    float32 SuggestedLowPassCutoffHz = 20000.0f;
    Mathematics::Vector3 ApparentDirection{};
};

/// Built-in spatial audio propagation estimator using a caller-supplied raycast callback.
/// Zero external library dependencies; safe to call from any thread whose raycast callback is thread-safe.
class AcousticPropagation
{
  public:
    /// Traces multi-bounce rays on a Fibonacci sphere around the listener to gather
    /// early-reflection delay taps, enclosure ratio, mean free path, and RT60 decay.
    static PropagationEstimate EstimatePropagation(const Mathematics::Vector3& listenerPosition,
                                                   const Mathematics::Vector3& sourcePosition,
                                                   const AcousticRaycastCallback& raycast,
                                                   const PropagationConfig& config = {});

    /// Estimates RT60 reverberation time (seconds) via the Eyring formula expressed in mean free path.
    static float32 EstimateRt60Seconds(float32 meanFreePathMeters,
                                       float32 averageAbsorption,
                                       float32 speedOfSoundMetersPerSecond = kSpeedOfSoundMetersPerSecond);

    /// Computes Fresnel/detour edge-diffraction attenuation around `edgePoint` using a
    /// three-band barrier diffraction model (250 Hz, 1000 Hz, 4000 Hz).
    static DiffractionResult ComputeEdgeDiffraction(
        const Mathematics::Vector3& listenerPosition,
        const Mathematics::Vector3& sourcePosition,
        const Mathematics::Vector3& edgePoint,
        bool directPathBlocked = true,
        float32 speedOfSoundMetersPerSecond = kSpeedOfSoundMetersPerSecond);

    /// Evaluates direct line of sight with `raycast` and computes edge-diffraction attenuation
    /// when the straight-line path between listener and source is obstructed.
    static DiffractionResult EvaluateEdgeDiffraction(
        const Mathematics::Vector3& listenerPosition,
        const Mathematics::Vector3& sourcePosition,
        const Mathematics::Vector3& edgePoint,
        const AcousticRaycastCallback& raycast,
        float32 speedOfSoundMetersPerSecond = kSpeedOfSoundMetersPerSecond);
};

} // namespace GameEngine::Audio
