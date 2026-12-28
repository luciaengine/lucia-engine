#include "Ocean/OceanCutoutSpray.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine::Ocean
{
namespace
{
constexpr float32 kMinDirectionLengthSq = 1.0e-8f;
constexpr float32 kMinLifetimeSeconds = 0.05f;
constexpr float32 kMinScaleMeters = 0.01f;
constexpr float32 kMinSteepnessRampSpan = 0.1f;
constexpr float32 kTwoPi = 2.0f * std::numbers::pi_v<float32>;
constexpr uint32 kHashStepA = 747796405u;
constexpr uint32 kHashStepB = 2891336453u;
constexpr uint32 kHashStepC = 277803737u;

uint32 MixHash(uint32 state)
{
    uint32 mixed = state * kHashStepA + kHashStepB;
    uint32 word = ((mixed >> ((mixed >> 28u) + 4u)) ^ mixed) * kHashStepC;
    return (word >> 22u) ^ word;
}

Mathematics::Vector2 SafeNormalizeWind(const Mathematics::Vector2& windDirection)
{
    if (!std::isfinite(windDirection.x) || !std::isfinite(windDirection.y))
        return Mathematics::Vector2(1.0f, 0.0f);
    const float32 lengthSq = windDirection.x * windDirection.x + windDirection.y * windDirection.y;
    if (lengthSq < kMinDirectionLengthSq)
        return Mathematics::Vector2(1.0f, 0.0f);
    const float32 invLength = 1.0f / std::sqrt(lengthSq);
    return Mathematics::Vector2(windDirection.x * invLength, windDirection.y * invLength);
}

void UpdateBasis(OceanSprayCardInstance& instance)
{
    const Mathematics::Vector3 worldUp(0.0f, 1.0f, 0.0f);
    const Mathematics::Vector3 fallbackRight(1.0f, 0.0f, 0.0f);
    const float32 cosRoll = std::cos(instance.RollRadians);
    const float32 sinRoll = std::sin(instance.RollRadians);

    if (instance.Kind == OceanSprayCardKind::Ribbon)
    {
        const Mathematics::Vector3 motionDir = instance.Velocity.NormalizeOr(worldUp);
        const Mathematics::Vector3 refAxis = std::abs(Mathematics::Vector3::Dot(motionDir, worldUp)) > 0.95f
                                                 ? fallbackRight
                                                 : worldUp;
        const Mathematics::Vector3 side = Mathematics::Vector3::Cross(motionDir, refAxis).NormalizeOr(fallbackRight);
        instance.AxisUp = motionDir;
        instance.AxisRight = side;
        return;
    }

    const Mathematics::Vector3 baseRight(cosRoll, sinRoll, 0.0f);
    const Mathematics::Vector3 baseUp(-sinRoll, cosRoll, 0.0f);
    instance.AxisRight = baseRight;
    instance.AxisUp = baseUp;
}

void UpdateAppearance(OceanSprayCardInstance& instance, const OceanCutoutSpraySettings& settings)
{
    const float32 safeLifetime = std::max(instance.LifetimeSeconds, kMinLifetimeSeconds);
    instance.NormalizedAge = Math::Clamp01(instance.AgeSeconds / safeLifetime);

    const float32 baseScale = std::isfinite(settings.BaseScaleMeters)
                                  ? std::max(settings.BaseScaleMeters, kMinScaleMeters)
                                  : kMinScaleMeters;
    const float32 growth = std::isfinite(settings.ScaleGrowthFactor) ? std::max(settings.ScaleGrowthFactor, 0.1f) : 1.0f;
    const float32 size = baseScale * Math::Lerp(1.0f, growth, instance.NormalizedAge);
    const float32 stretch = std::isfinite(settings.RibbonStretchFactor)
                                ? std::max(settings.RibbonStretchFactor, 1.0f)
                                : 1.0f;

    instance.WidthMeters = size;
    instance.HeightMeters = instance.Kind == OceanSprayCardKind::Ribbon ? size * stretch : size;
    instance.Opacity = OceanCutoutSprayEmitter::ComputeFadeEnvelope(instance.NormalizedAge,
                                                                    settings.FadeInFraction,
                                                                    settings.FadeOutStartFraction);
    instance.AlphaCutout = OceanCutoutSprayEmitter::ComputeAlphaCutout(instance.Opacity, settings.AlphaCutoutThreshold);
}
} // namespace

OceanCutoutSprayEmitter::OceanCutoutSprayEmitter(const OceanCutoutSpraySettings& settings, uint32 initialSeed)
    : m_Settings(settings), m_Seed(initialSeed)
{
}

void OceanCutoutSprayEmitter::SetSettings(const OceanCutoutSpraySettings& settings)
{
    m_Settings = settings;
}

void OceanCutoutSprayEmitter::ResetSeed(uint32 seed)
{
    m_Seed = seed;
}

void OceanCutoutSprayEmitter::Clear()
{
    m_Instances.clear();
}

uint32 OceanCutoutSprayEmitter::NextHash()
{
    m_Seed = MixHash(m_Seed + 1u);
    return m_Seed;
}

float32 OceanCutoutSprayEmitter::NextUnitFloat()
{
    return static_cast<float32>(NextHash() >> 8u) / 16777216.0f;
}

float32 OceanCutoutSprayEmitter::ComputeFadeEnvelope(float32 normalizedAge,
                                                     float32 fadeInFraction,
                                                     float32 fadeOutStartFraction)
{
    if (!std::isfinite(normalizedAge) || normalizedAge <= 0.0f || normalizedAge >= 1.0f)
        return 0.0f;

    const float32 safeFadeIn = std::isfinite(fadeInFraction) ? Math::Clamp01(fadeInFraction) : 0.0f;
    const float32 safeFadeOutStart = std::isfinite(fadeOutStartFraction)
                                         ? std::clamp(fadeOutStartFraction, safeFadeIn, 1.0f)
                                         : 1.0f;

    const float32 fadeIn = safeFadeIn > 1.0e-4f ? Math::SmoothStep(0.0f, safeFadeIn, normalizedAge) : 1.0f;
    const float32 fadeOut = safeFadeOutStart < 1.0f - 1.0e-4f
                                ? (1.0f - Math::SmoothStep(safeFadeOutStart, 1.0f, normalizedAge))
                                : 1.0f;
    return Math::Clamp01(fadeIn * fadeOut);
}

float32 OceanCutoutSprayEmitter::ComputeAlphaCutout(float32 opacity, float32 baseCutoutThreshold)
{
    const float32 clampedOpacity = std::isfinite(opacity) ? Math::Clamp01(opacity) : 0.0f;
    const float32 clampedBase = std::isfinite(baseCutoutThreshold) ? Math::Clamp01(baseCutoutThreshold) : 0.35f;
    return Math::Lerp(1.0f, clampedBase, clampedOpacity);
}

uint32 OceanCutoutSprayEmitter::EmitFromCrests(std::span<const OceanSprayCrestSample> crests,
                                               const Mathematics::Vector2& windDirection)
{
    if (m_Settings.MaxInstances == 0u || m_Settings.CardsPerCrest == 0u)
        return 0u;
    if (m_Instances.size() >= static_cast<std::size_t>(m_Settings.MaxInstances))
        return 0u;

    const float32 spawnProbability = std::isfinite(m_Settings.SpawnProbability)
                                         ? Math::Clamp01(m_Settings.SpawnProbability)
                                         : 0.0f;
    if (spawnProbability <= 0.0f)
        return 0u;

    const float32 steepnessThreshold = std::isfinite(m_Settings.SteepnessThreshold)
                                           ? std::max(m_Settings.SteepnessThreshold, 0.0f)
                                           : 0.0f;
    const float32 minWindSpeed = std::isfinite(m_Settings.MinWindSpeedMetersPerSecond)
                                     ? std::max(m_Settings.MinWindSpeedMetersPerSecond, 0.0f)
                                     : 0.0f;
    const float32 baseLifetime = std::isfinite(m_Settings.LifetimeSeconds)
                                     ? std::max(m_Settings.LifetimeSeconds, kMinLifetimeSeconds)
                                     : kMinLifetimeSeconds;
    const float32 jitterFraction = std::isfinite(m_Settings.LifetimeJitter)
                                       ? std::clamp(m_Settings.LifetimeJitter, 0.0f, 0.9f)
                                       : 0.0f;
    const float32 launchSpeed = std::isfinite(m_Settings.LaunchSpeedMetersPerSecond)
                                    ? std::max(m_Settings.LaunchSpeedMetersPerSecond, 0.0f)
                                    : 0.0f;
    const float32 driftFactor = std::isfinite(m_Settings.WindDriftFactor)
                                    ? std::max(m_Settings.WindDriftFactor, 0.0f)
                                    : 0.0f;
    const float32 maxSpin = std::isfinite(m_Settings.MaxSpinRadiansPerSecond)
                                ? std::max(m_Settings.MaxSpinRadiansPerSecond, 0.0f)
                                : 0.0f;

    const Mathematics::Vector2 unitWind = SafeNormalizeWind(windDirection);
    const Mathematics::Vector3 windAxis(unitWind.x, 0.0f, unitWind.y);
    const Mathematics::Vector3 crossAxis(-unitWind.y, 0.0f, unitWind.x);

    uint32 emittedCount = 0u;
    for (const OceanSprayCrestSample& crest : crests)
    {
        if (!std::isfinite(crest.CrestSteepness) || crest.CrestSteepness < steepnessThreshold)
            continue;
        if (!std::isfinite(crest.WindSpeedMetersPerSecond) || crest.WindSpeedMetersPerSecond < minWindSpeed)
            continue;

        const float32 rampSpan = std::max(steepnessThreshold, kMinSteepnessRampSpan);
        const float32 steepnessFactor = Math::Clamp01((crest.CrestSteepness - steepnessThreshold) / rampSpan);
        const float32 slotProbability = spawnProbability * (0.4f + 0.6f * steepnessFactor);
        const Mathematics::Vector3 normal = crest.SurfaceNormal.NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
        const Mathematics::Vector3 windVelocity = windAxis * (crest.WindSpeedMetersPerSecond * driftFactor);

        for (uint32 slotIndex = 0u; slotIndex < m_Settings.CardsPerCrest; ++slotIndex)
        {
            if (m_Instances.size() >= static_cast<std::size_t>(m_Settings.MaxInstances))
                return emittedCount;
            if (NextUnitFloat() > slotProbability)
                continue;

            const uint32 instanceSeed = NextHash();
            const float32 spreadAlong = NextSignedFloat() * 0.45f;
            const float32 spreadCross = NextSignedFloat() * 0.65f;
            const float32 speedScale = 0.65f + 0.7f * NextUnitFloat() + 0.45f * steepnessFactor;
            const float32 upwardBoost = 0.45f + 0.55f * NextUnitFloat();

            OceanSprayCardInstance instance{};
            instance.Seed = instanceSeed;
            instance.Kind = (instanceSeed & 1u) != 0u ? OceanSprayCardKind::Ribbon : OceanSprayCardKind::Card;
            instance.Position = crest.Position + windAxis * spreadAlong + crossAxis * spreadCross;

            const Mathematics::Vector3 ejectDir =
                (normal * 0.65f + Mathematics::Vector3(0.0f, upwardBoost, 0.0f) + windAxis * 0.35f)
                    .NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
            instance.Velocity = crest.SurfaceVelocity + windVelocity + ejectDir * (launchSpeed * speedScale);
            instance.LifetimeSeconds = std::max(baseLifetime * (1.0f + NextSignedFloat() * jitterFraction),
                                                kMinLifetimeSeconds);
            instance.AgeSeconds = 0.0f;
            instance.RollRadians = NextUnitFloat() * kTwoPi;
            instance.SpinRadiansPerSecond = NextSignedFloat() * maxSpin;
            UpdateBasis(instance);
            UpdateAppearance(instance, m_Settings);

            m_Instances.push_back(instance);
            ++emittedCount;
        }
    }
    return emittedCount;
}

void OceanCutoutSprayEmitter::Step(float32 deltaTimeSeconds,
                                   const Mathematics::Vector2& windDirection,
                                   float32 windSpeedMetersPerSecond)
{
    if (!std::isfinite(deltaTimeSeconds) || deltaTimeSeconds <= 0.0f)
        return;

    const float32 safeWindSpeed = std::isfinite(windSpeedMetersPerSecond)
                                      ? std::max(windSpeedMetersPerSecond, 0.0f)
                                      : 0.0f;
    const float32 driftFactor = std::isfinite(m_Settings.WindDriftFactor)
                                    ? std::max(m_Settings.WindDriftFactor, 0.0f)
                                    : 0.0f;
    const float32 gravity = std::isfinite(m_Settings.GravityMetersPerSecondSquared)
                                ? std::max(m_Settings.GravityMetersPerSecondSquared, 0.0f)
                                : 0.0f;
    const float32 dragRate = std::isfinite(m_Settings.AirDragPerSecond)
                                 ? std::max(m_Settings.AirDragPerSecond, 0.0f)
                                 : 0.0f;

    const Mathematics::Vector2 unitWind = SafeNormalizeWind(windDirection);
    const Mathematics::Vector3 targetWindVelocity(unitWind.x * safeWindSpeed * driftFactor,
                                                  0.0f,
                                                  unitWind.y * safeWindSpeed * driftFactor);
    const float32 dragBlend = Math::Clamp01(1.0f - std::exp(-dragRate * deltaTimeSeconds));

    std::size_t writeIndex = 0u;
    for (std::size_t readIndex = 0u; readIndex < m_Instances.size(); ++readIndex)
    {
        OceanSprayCardInstance instance = m_Instances[readIndex];
        instance.AgeSeconds += deltaTimeSeconds;
        if (instance.AgeSeconds >= instance.LifetimeSeconds)
            continue;

        const Mathematics::Vector3 windPull = (targetWindVelocity - instance.Velocity) * dragBlend;
        instance.Velocity = instance.Velocity + windPull + Mathematics::Vector3(0.0f, -gravity * deltaTimeSeconds, 0.0f);
        instance.Position = instance.Position + instance.Velocity * deltaTimeSeconds;
        instance.RollRadians = Math::Wrap(instance.RollRadians + instance.SpinRadiansPerSecond * deltaTimeSeconds,
                                          kTwoPi);
        UpdateBasis(instance);
        UpdateAppearance(instance, m_Settings);

        m_Instances[writeIndex] = instance;
        ++writeIndex;
    }
    m_Instances.resize(writeIndex);
}

} // namespace GameEngine::Ocean
