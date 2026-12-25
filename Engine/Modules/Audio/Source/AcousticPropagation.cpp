#include "Audio/AcousticPropagation.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine::Audio
{
namespace
{

constexpr float32 kGoldenAngleRadians = 2.39996323f;
constexpr float32 kAirAbsorptionLowPerMeter = 0.0002f;
constexpr float32 kAirAbsorptionMidPerMeter = 0.0012f;
constexpr float32 kAirAbsorptionHighPerMeter = 0.0055f;
constexpr float32 kMaxRt60Seconds = 20.0f;
constexpr float32 kMinimumSegmentLength = 1.0e-4f;
constexpr float32 kDelayMergeWindowSeconds = 0.002f;
constexpr float32 kDirectionMergeDotThreshold = 0.92f;
constexpr float32 kMinReflectivityThreshold = 1.0e-3f;
constexpr float32 kLowFreqHz = 250.0f;
constexpr float32 kMidFreqHz = 1000.0f;
constexpr float32 kHighFreqHz = 4000.0f;
constexpr float32 kSabinePrefactor = 13.8155106f; // 6 * ln(10)

Mathematics::Vector3 ComputeAirAbsorption(float32 distanceMeters)
{
    const float32 dist = std::max(0.0f, distanceMeters);
    return Mathematics::Vector3{
        std::exp(-kAirAbsorptionLowPerMeter * dist),
        std::exp(-kAirAbsorptionMidPerMeter * dist),
        std::exp(-kAirAbsorptionHighPerMeter * dist),
    };
}

Mathematics::Vector3 ComputeBandReflectivity(float32 absorption)
{
    const float32 clamped = Math::Clamp01(absorption);
    const float32 absLow = Math::Clamp01(clamped * 0.7f);
    const float32 absMid = clamped;
    const float32 absHigh = Math::Clamp01(clamped * 1.3f);
    return Mathematics::Vector3{
        1.0f - absLow,
        1.0f - absMid,
        1.0f - absHigh,
    };
}

Mathematics::Vector3 FibonacciSphereDirection(uint32 index, uint32 totalCount)
{
    const float32 y =
        1.0f - (2.0f * (static_cast<float32>(index) + 0.5f) / static_cast<float32>(totalCount));
    const float32 radiusAtY = std::sqrt(std::max(0.0f, 1.0f - y * y));
    const float32 theta = kGoldenAngleRadians * static_cast<float32>(index);
    return Mathematics::Vector3{
        std::cos(theta) * radiusAtY,
        y,
        std::sin(theta) * radiusAtY,
    };
}

float32 ComputeBarrierGain(float32 pathDifferenceMeters,
                           float32 frequencyHz,
                           float32 speedOfSoundMetersPerSecond)
{
    const float32 wavelength = speedOfSoundMetersPerSecond / frequencyHz;
    if (wavelength <= kMinimumSegmentLength)
        return 1.0f;
    const float32 fresnelNumber = (2.0f * std::max(0.0f, pathDifferenceMeters)) / wavelength;
    const float32 insertionLossDb = 10.0f * std::log10(std::max(1.0f, 3.0f + 20.0f * fresnelNumber));
    return Math::Clamp01(std::pow(10.0f, -insertionLossDb * 0.05f));
}

bool IsPathClear(const Mathematics::Vector3& start,
                 const Mathematics::Vector3& end,
                 float32 endBiasMeters,
                 const AcousticRaycastCallback& raycast)
{
    const Mathematics::Vector3 delta = end - start;
    const float32 distance = delta.Length();
    if (distance <= endBiasMeters + kMinimumSegmentLength)
        return true;

    const Mathematics::Vector3 direction = delta * (1.0f / distance);
    const AcousticRayHit hit = raycast(start, direction, distance - endBiasMeters);
    return !hit.Hit;
}

void InsertOrMergeTap(std::vector<EarlyReflectionTap>& taps, const EarlyReflectionTap& candidate)
{
    for (EarlyReflectionTap& existing : taps)
    {
        if (existing.BounceOrder != candidate.BounceOrder)
            continue;
        if (std::fabs(existing.DelaySeconds - candidate.DelaySeconds) > kDelayMergeWindowSeconds)
            continue;
        const float32 alignment =
            Mathematics::Vector3::Dot(existing.DirectionFromListener, candidate.DirectionFromListener);
        if (alignment >= kDirectionMergeDotThreshold)
        {
            if (candidate.Gain > existing.Gain)
                existing = candidate;
            return;
        }
    }
    taps.push_back(candidate);
}

} // namespace

PropagationEstimate AcousticPropagation::EstimatePropagation(
    const Mathematics::Vector3& listenerPosition,
    const Mathematics::Vector3& sourcePosition,
    const AcousticRaycastCallback& raycast,
    const PropagationConfig& config)
{
    PropagationEstimate estimate{};
    const Mathematics::Vector3 directDelta = sourcePosition - listenerPosition;
    estimate.DirectDistanceMeters = directDelta.Length();

    if (!raycast || config.RayCount == 0u)
        return estimate;

    const float32 speedOfSound =
        config.SpeedOfSoundMetersPerSecond > 1.0f ? config.SpeedOfSoundMetersPerSecond
                                                  : kSpeedOfSoundMetersPerSecond;
    const float32 maxRayDistance = std::max(0.1f, config.MaxRayDistanceMeters);
    const float32 offset = std::max(0.0f, config.ReflectionOffsetMeters);
    const float32 captureRadius = std::max(0.05f, config.SourceCaptureRadiusMeters);
    const uint32 rayCount = std::clamp(config.RayCount, 1u, 512u);
    const uint32 maxBounces = std::min(config.MaxBounces, 8u);

    estimate.DirectLineOfSight = IsPathClear(listenerPosition, sourcePosition, offset * 2.0f, raycast);

    uint32 firstHitCount = 0u;
    float32 firstHitDistanceSum = 0.0f;
    float32 absorptionSum = 0.0f;
    std::vector<EarlyReflectionTap> candidateTaps;

    for (uint32 rayIndex = 0u; rayIndex < rayCount; ++rayIndex)
    {
        const Mathematics::Vector3 initialDirection = FibonacciSphereDirection(rayIndex, rayCount);
        Mathematics::Vector3 currentOrigin = listenerPosition;
        Mathematics::Vector3 currentDirection = initialDirection;
        Mathematics::Vector3 cumulativeReflectivity{1.0f, 1.0f, 1.0f};
        float32 accumulatedPathMeters = 0.0f;

        for (uint32 bounce = 0u; bounce < maxBounces; ++bounce)
        {
            const AcousticRayHit hit = raycast(currentOrigin, currentDirection, maxRayDistance);
            if (!hit.Hit || hit.Distance <= kMinimumSegmentLength)
                break;

            if (bounce == 0u)
            {
                ++firstHitCount;
                firstHitDistanceSum += hit.Distance;
                absorptionSum += Math::Clamp01(hit.Material.Absorption);
            }

            accumulatedPathMeters += hit.Distance;

            Mathematics::Vector3 normal = hit.Normal.NormalizeOr(currentDirection * -1.0f);
            if (Mathematics::Vector3::Dot(normal, currentDirection) > 0.0f)
                normal = normal * -1.0f;

            const Mathematics::Vector3 bounceReflectivity =
                ComputeBandReflectivity(hit.Material.Absorption);
            cumulativeReflectivity.x *= bounceReflectivity.x;
            cumulativeReflectivity.y *= bounceReflectivity.y;
            cumulativeReflectivity.z *= bounceReflectivity.z;

            const float32 maxReflectivity = std::max(
                {cumulativeReflectivity.x, cumulativeReflectivity.y, cumulativeReflectivity.z});
            if (maxReflectivity < kMinReflectivityThreshold)
                break;

            const float32 incidence = Mathematics::Vector3::Dot(currentDirection, normal);
            const Mathematics::Vector3 reflectedDirection =
                (currentDirection - normal * (2.0f * incidence)).NormalizeOr(normal);

            const Mathematics::Vector3 bounceOrigin = hit.Position + normal * offset;
            const Mathematics::Vector3 toSource = sourcePosition - bounceOrigin;
            const float32 sourceDistance = toSource.Length();
            if (sourceDistance > kMinimumSegmentLength)
            {
                const float32 projection = Mathematics::Vector3::Dot(toSource, reflectedDirection);
                if (projection > 0.0f)
                {
                    const Mathematics::Vector3 closestPointDelta =
                        toSource - reflectedDirection * projection;
                    if (closestPointDelta.Length() <= captureRadius &&
                        IsPathClear(bounceOrigin, sourcePosition, offset * 2.0f, raycast))
                    {
                        const float32 totalPathMeters = accumulatedPathMeters + sourceDistance;
                        const float32 distanceAttenuation =
                            1.0f / std::max(1.0f, totalPathMeters);
                        const Mathematics::Vector3 air = ComputeAirAbsorption(totalPathMeters);

                        EarlyReflectionTap tap{};
                        tap.PathLengthMeters = totalPathMeters;
                        tap.DelaySeconds = totalPathMeters / speedOfSound;
                        tap.DirectionFromListener = initialDirection;
                        tap.BounceOrder = bounce + 1u;
                        tap.BandGain = Mathematics::Vector3{
                            cumulativeReflectivity.x * air.x * distanceAttenuation,
                            cumulativeReflectivity.y * air.y * distanceAttenuation,
                            cumulativeReflectivity.z * air.z * distanceAttenuation,
                        };
                        tap.Gain = (tap.BandGain.x + tap.BandGain.y + tap.BandGain.z) / 3.0f;
                        InsertOrMergeTap(candidateTaps, tap);
                    }
                }
            }

            currentOrigin = bounceOrigin;
            currentDirection = reflectedDirection;
        }
    }

    if (firstHitCount > 0u)
    {
        estimate.EnclosureRatio =
            static_cast<float32>(firstHitCount) / static_cast<float32>(rayCount);
        estimate.MeanFreePathMeters = firstHitDistanceSum / static_cast<float32>(firstHitCount);
        estimate.AverageAbsorption = absorptionSum / static_cast<float32>(firstHitCount);
        estimate.EstimatedRt60Seconds =
            EstimateRt60Seconds(estimate.MeanFreePathMeters, estimate.AverageAbsorption, speedOfSound) *
            estimate.EnclosureRatio;

        const float32 radiusCubed = estimate.MeanFreePathMeters * estimate.MeanFreePathMeters *
                                    estimate.MeanFreePathMeters;
        estimate.EstimatedRoomVolumeCubicMeters =
            (4.0f / 3.0f) * std::numbers::pi_v<float32> * radiusCubed * estimate.EnclosureRatio;
    }

    std::sort(candidateTaps.begin(), candidateTaps.end(),
              [](const EarlyReflectionTap& a, const EarlyReflectionTap& b) {
                  return a.Gain > b.Gain;
              });
    if (candidateTaps.size() > config.MaxEarlyReflectionTaps)
        candidateTaps.resize(config.MaxEarlyReflectionTaps);

    std::sort(candidateTaps.begin(), candidateTaps.end(),
              [](const EarlyReflectionTap& a, const EarlyReflectionTap& b) {
                  return a.DelaySeconds < b.DelaySeconds;
              });

    float32 earlyEnergy = 0.0f;
    for (const EarlyReflectionTap& tap : candidateTaps)
        earlyEnergy += tap.Gain * tap.Gain;
    estimate.EarlyEnergy = earlyEnergy;
    estimate.EarlyReflections = std::move(candidateTaps);
    return estimate;
}

float32 AcousticPropagation::EstimateRt60Seconds(float32 meanFreePathMeters,
                                                 float32 averageAbsorption,
                                                 float32 speedOfSoundMetersPerSecond)
{
    if (meanFreePathMeters <= kMinimumSegmentLength || speedOfSoundMetersPerSecond <= 1.0f)
        return 0.0f;

    const float32 alpha = Math::Clamp01(averageAbsorption);
    if (alpha <= 1.0e-4f)
        return kMaxRt60Seconds;
    if (alpha >= 0.9999f)
        return 0.0f;

    const float32 eyringDenominator = -std::log(1.0f - alpha);
    const float32 rt60 = (kSabinePrefactor * meanFreePathMeters) /
                         (speedOfSoundMetersPerSecond * eyringDenominator);
    return std::clamp(rt60, 0.0f, kMaxRt60Seconds);
}

DiffractionResult AcousticPropagation::ComputeEdgeDiffraction(
    const Mathematics::Vector3& listenerPosition,
    const Mathematics::Vector3& sourcePosition,
    const Mathematics::Vector3& edgePoint,
    bool directPathBlocked,
    float32 speedOfSoundMetersPerSecond)
{
    DiffractionResult result{};
    const Mathematics::Vector3 directDelta = sourcePosition - listenerPosition;
    result.DirectDistanceMeters = directDelta.Length();

    const Mathematics::Vector3 listenerToEdge = edgePoint - listenerPosition;
    const Mathematics::Vector3 sourceToEdge = edgePoint - sourcePosition;
    result.DetourDistanceMeters = listenerToEdge.Length() + sourceToEdge.Length();

    if (!directPathBlocked)
    {
        result.ApparentDirection = directDelta.NormalizeOr(Mathematics::Vector3(0.0f, 0.0f, 1.0f));
        return result;
    }

    const float32 speedOfSound =
        speedOfSoundMetersPerSecond > 1.0f ? speedOfSoundMetersPerSecond
                                           : kSpeedOfSoundMetersPerSecond;

    result.IsBlocked = true;
    result.PathDifferenceMeters =
        std::max(0.0f, result.DetourDistanceMeters - result.DirectDistanceMeters);
    result.AttenuationLow = ComputeBarrierGain(result.PathDifferenceMeters, kLowFreqHz, speedOfSound);
    result.AttenuationMid = ComputeBarrierGain(result.PathDifferenceMeters, kMidFreqHz, speedOfSound);
    result.AttenuationHigh =
        ComputeBarrierGain(result.PathDifferenceMeters, kHighFreqHz, speedOfSound);
    result.BroadbandGain =
        (result.AttenuationLow + result.AttenuationMid + result.AttenuationHigh) / 3.0f;

    const float32 spectralRatio =
        result.AttenuationLow > 1.0e-5f
            ? Math::Clamp01(result.AttenuationHigh / result.AttenuationLow)
            : 1.0f;
    result.SuggestedLowPassCutoffHz = std::clamp(300.0f + 19700.0f * spectralRatio, 300.0f, 20000.0f);
    result.ApparentDirection =
        listenerToEdge.NormalizeOr(directDelta.NormalizeOr(Mathematics::Vector3(0.0f, 0.0f, 1.0f)));
    return result;
}

DiffractionResult AcousticPropagation::EvaluateEdgeDiffraction(
    const Mathematics::Vector3& listenerPosition,
    const Mathematics::Vector3& sourcePosition,
    const Mathematics::Vector3& edgePoint,
    const AcousticRaycastCallback& raycast,
    float32 speedOfSoundMetersPerSecond)
{
    const bool blocked =
        raycast ? !IsPathClear(listenerPosition, sourcePosition, 0.01f, raycast) : false;
    return ComputeEdgeDiffraction(listenerPosition, sourcePosition, edgePoint, blocked,
                                  speedOfSoundMetersPerSecond);
}

} // namespace GameEngine::Audio
