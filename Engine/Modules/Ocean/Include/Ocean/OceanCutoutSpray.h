#pragma once

#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "Types/Types.h"

#include <span>
#include <vector>

namespace GameEngine::Ocean
{

/// Geometry orientation mode for an alpha-cutout flying spray descriptor.
enum class OceanSprayCardKind : uint32
{
    Card = 0u,
    Ribbon = 1u,
};

/// Input wave-crest candidate evaluated for cutout spray emission.
struct OceanSprayCrestSample
{
    Mathematics::WorldPosition Position{};
    Mathematics::Vector3 SurfaceNormal{0.0f, 1.0f, 0.0f};
    Mathematics::Vector3 SurfaceVelocity{};
    float32 CrestSteepness = 0.0f;
    float32 WindSpeedMetersPerSecond = 0.0f;
};

/// Tuning parameters for crest-spawned alpha-cutout flying spray cards and ribbons.
struct OceanCutoutSpraySettings
{
    float32 SteepnessThreshold = 0.45f;
    float32 MinWindSpeedMetersPerSecond = 3.0f;
    float32 SpawnProbability = 1.0f;
    uint32 CardsPerCrest = 3u;
    uint32 MaxInstances = 256u;
    float32 LifetimeSeconds = 1.4f;
    float32 LifetimeJitter = 0.35f;
    float32 BaseScaleMeters = 0.85f;
    float32 ScaleGrowthFactor = 1.75f;
    float32 LaunchSpeedMetersPerSecond = 4.2f;
    float32 WindDriftFactor = 0.65f;
    float32 GravityMetersPerSecondSquared = 9.81f;
    float32 AirDragPerSecond = 0.55f;
    float32 MaxSpinRadiansPerSecond = 2.4f;
    float32 AlphaCutoutThreshold = 0.35f;
    float32 FadeInFraction = 0.12f;
    float32 FadeOutStartFraction = 0.55f;
    float32 RibbonStretchFactor = 2.2f;
};

/// Compact instance descriptor for a ballistic alpha-cutout spray card or velocity-aligned ribbon.
struct OceanSprayCardInstance
{
    Mathematics::WorldPosition Position{};
    Mathematics::Vector3 Velocity{};
    Mathematics::Vector3 AxisRight{1.0f, 0.0f, 0.0f};
    Mathematics::Vector3 AxisUp{0.0f, 1.0f, 0.0f};
    float32 AgeSeconds = 0.0f;
    float32 LifetimeSeconds = 1.0f;
    float32 NormalizedAge = 0.0f;
    float32 WidthMeters = 0.85f;
    float32 HeightMeters = 0.85f;
    float32 RollRadians = 0.0f;
    float32 SpinRadiansPerSecond = 0.0f;
    float32 Opacity = 0.0f;
    float32 AlphaCutout = 1.0f;
    OceanSprayCardKind Kind = OceanSprayCardKind::Card;
    uint32 Seed = 0u;
};

/// Deterministic CPU emitter that builds crest-spawned flying spray card/ribbon descriptors.
/// Single-threaded owner affinity; complement to GPU spray compute particles.
class OceanCutoutSprayEmitter
{
public:
    explicit OceanCutoutSprayEmitter(const OceanCutoutSpraySettings& settings = {}, uint32 initialSeed = 1337u);

    void SetSettings(const OceanCutoutSpraySettings& settings);
    const OceanCutoutSpraySettings& GetSettings() const { return m_Settings; }

    void ResetSeed(uint32 seed);
    void Clear();

    /// Emits spray descriptors from wave crests that exceed steepness and wind thresholds.
    /// Returns the number of new descriptors appended (bounded by MaxInstances).
    uint32 EmitFromCrests(std::span<const OceanSprayCrestSample> crests,
                          const Mathematics::Vector2& windDirection);

    /// Advances live descriptors with ballistic gravity, air drag, wind drift, spin, and cutout fade.
    void Step(float32 deltaTimeSeconds,
              const Mathematics::Vector2& windDirection,
              float32 windSpeedMetersPerSecond);

    std::span<const OceanSprayCardInstance> GetInstances() const { return m_Instances; }
    uint32 GetInstanceCount() const { return static_cast<uint32>(m_Instances.size()); }

    /// Evaluates smooth fade-in / plateau / fade-out opacity in [0, 1] for normalizedAge in [0, 1].
    static float32 ComputeFadeEnvelope(float32 normalizedAge,
                                       float32 fadeInFraction,
                                       float32 fadeOutStartFraction);

    /// Maps opacity in [0, 1] onto an effective alpha-cutout discard threshold in [baseCutout, 1].
    static float32 ComputeAlphaCutout(float32 opacity, float32 baseCutoutThreshold);

private:
    uint32 NextHash();
    float32 NextUnitFloat();
    float32 NextSignedFloat() { return NextUnitFloat() * 2.0f - 1.0f; }

    OceanCutoutSpraySettings m_Settings{};
    uint32 m_Seed = 1337u;
    std::vector<OceanSprayCardInstance> m_Instances;
};

} // namespace GameEngine::Ocean
