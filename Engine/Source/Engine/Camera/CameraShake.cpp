#include "Engine/Camera/CameraShake.h"

#include "Mathematics/Interpolation.h"
#include "Noise/FractalNoise.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace GameEngine::Camera
{

namespace
{

constexpr float kTwoPi = 6.28318530717958647692f;
constexpr uint32_t kChannelSeedStride = 1013u;

Mathematics::Quaternion EulerRadiansToQuaternion(const Mathematics::Vector3& eulerRadians)
{
    // Yaw around +Y, pitch around +X, roll around +Z.
    const Mathematics::Quaternion qYaw =
        Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3{0.0f, 1.0f, 0.0f}, eulerRadians.y);
    const Mathematics::Quaternion qPitch =
        Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3{1.0f, 0.0f, 0.0f}, eulerRadians.x);
    const Mathematics::Quaternion qRoll =
        Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3{0.0f, 0.0f, 1.0f}, eulerRadians.z);
    return (qYaw * qPitch * qRoll).Normalized();
}

float ComputeAmplitudeSum(uint32_t octaves, float persistence)
{
    const uint32_t clampedOctaves = std::clamp(octaves, 1u, Noise::kMaxOctaves);
    float sum = 0.0f;
    float amplitude = 1.0f;
    for (uint32_t i = 0u; i < clampedOctaves; ++i)
    {
        sum += amplitude;
        amplitude *= persistence;
    }
    return std::max(sum, 1e-4f);
}

} // namespace

CameraPose CameraShakeOffset::ApplyToPose(const CameraPose& basePose) const
{
    CameraPose result = basePose;
    const Mathematics::Quaternion safeBaseRot = basePose.Rotation.Normalized();
    result.Position = basePose.Position + safeBaseRot.Rotate(TranslationOffset);
    result.Rotation = (safeBaseRot * RotationOffset).Normalized();
    return result;
}

CameraShake::CameraShake(const CameraShakeConfig& config)
{
    SetConfig(config);
}

void CameraShake::SetConfig(const CameraShakeConfig& config)
{
    m_Config = config;
    m_Config.TraumaDecayPerSecond = std::max(m_Config.TraumaDecayPerSecond, 0.0f);
    m_Config.NoiseFrequency = std::max(m_Config.NoiseFrequency, 0.0f);
    m_Config.NoiseOctaves = std::clamp(m_Config.NoiseOctaves, 1u, Noise::kMaxOctaves);
    m_Config.Lacunarity = std::max(m_Config.Lacunarity, 1.0f);
    m_Config.Persistence = Math::Clamp01(m_Config.Persistence);
}

void CameraShake::AddTrauma(float amount)
{
    if (!std::isfinite(amount) || amount <= 0.0f)
        return;
    m_Trauma = Math::Clamp01(m_Trauma + amount);
}

void CameraShake::SetTrauma(float trauma)
{
    if (!std::isfinite(trauma))
        return;
    m_Trauma = Math::Clamp01(trauma);
}

void CameraShake::AddDirectionalImpulse(const Mathematics::Vector3& translationOffset,
                                        float durationSeconds,
                                        float decayRate,
                                        float oscillationFrequencyHz)
{
    CameraShakeImpulse impulse{};
    impulse.TranslationOffset = translationOffset;
    impulse.DurationSeconds = durationSeconds;
    impulse.DecayRate = decayRate;
    impulse.OscillationFrequencyHz = oscillationFrequencyHz;
    AddImpulse(impulse);
}

void CameraShake::AddImpulse(const CameraShakeImpulse& impulse)
{
    if (!std::isfinite(impulse.DurationSeconds) || impulse.DurationSeconds <= 0.0f)
        return;

    const float magnitude = impulse.TranslationOffset.Length() + impulse.RotationOffsetRadians.Length();
    if (!std::isfinite(magnitude) || magnitude <= 0.0f)
        return;

    ActiveImpulse entry{};
    entry.Params = impulse;
    entry.Params.DecayRate = std::max(entry.Params.DecayRate, 0.0f);
    entry.Params.OscillationFrequencyHz = std::max(entry.Params.OscillationFrequencyHz, 0.0f);
    entry.ElapsedSeconds = 0.0f;
    entry.PeakWeight = magnitude;

    if (m_ActiveImpulseCount < kMaxActiveImpulses)
    {
        m_Impulses[m_ActiveImpulseCount++] = entry;
        return;
    }

    // Replace the weakest remaining impulse so high-priority impacts are never dropped.
    size_t weakestIndex = 0u;
    float weakestStrength = std::numeric_limits<float>::max();
    for (size_t i = 0u; i < kMaxActiveImpulses; ++i)
    {
        const ActiveImpulse& candidate = m_Impulses[i];
        const float remainingRatio =
            1.0f - Math::Clamp01(candidate.ElapsedSeconds / candidate.Params.DurationSeconds);
        const float effectiveStrength = candidate.PeakWeight * remainingRatio;
        if (effectiveStrength < weakestStrength)
        {
            weakestStrength = effectiveStrength;
            weakestIndex = i;
        }
    }
    m_Impulses[weakestIndex] = entry;
}

float CameraShake::ComputeIntensity(float trauma) const
{
    const float clamped = Math::Clamp01(trauma);
    if (m_Config.Falloff == CameraShakeFalloff::Cubic)
        return clamped * clamped * clamped;
    return clamped * clamped;
}

float CameraShake::SampleNoiseChannel(float time, uint32_t channelIndex) const
{
    const Noise::NoiseFramePoint2D point{
        Mathematics::Vector2{0.0f, 0.0f},
        Mathematics::Vector2{time * m_Config.NoiseFrequency, static_cast<float>(channelIndex) * 19.37f}};
    const float raw = Noise::FBMNoise2D(
        point,
        1.0f,
        1.0f,
        m_Config.NoiseOctaves,
        m_Config.Seed + channelIndex * kChannelSeedStride,
        m_Config.Lacunarity,
        m_Config.Persistence);
    const float normalizer = ComputeAmplitudeSum(m_Config.NoiseOctaves, m_Config.Persistence);
    return std::clamp(raw / normalizer, -1.0f, 1.0f);
}

CameraShakeOffset CameraShake::Evaluate() const
{
    CameraShakeOffset offset{};
    offset.Trauma = m_Trauma;
    offset.Intensity = ComputeIntensity(m_Trauma);

    if (offset.Intensity > 0.0f)
    {
        offset.TranslationOffset.x =
            m_Config.MaxTranslationOffset.x * offset.Intensity * SampleNoiseChannel(m_ElapsedSeconds, 0u);
        offset.TranslationOffset.y =
            m_Config.MaxTranslationOffset.y * offset.Intensity * SampleNoiseChannel(m_ElapsedSeconds, 1u);
        offset.TranslationOffset.z =
            m_Config.MaxTranslationOffset.z * offset.Intensity * SampleNoiseChannel(m_ElapsedSeconds, 2u);

        offset.RotationOffsetRadians.x =
            m_Config.MaxRotationOffsetRadians.x * offset.Intensity * SampleNoiseChannel(m_ElapsedSeconds, 3u);
        offset.RotationOffsetRadians.y =
            m_Config.MaxRotationOffsetRadians.y * offset.Intensity * SampleNoiseChannel(m_ElapsedSeconds, 4u);
        offset.RotationOffsetRadians.z =
            m_Config.MaxRotationOffsetRadians.z * offset.Intensity * SampleNoiseChannel(m_ElapsedSeconds, 5u);
    }

    for (size_t i = 0u; i < m_ActiveImpulseCount; ++i)
    {
        const ActiveImpulse& impulse = m_Impulses[i];
        const float duration = std::max(impulse.Params.DurationSeconds, 1e-4f);
        const float progress = Math::Clamp01(impulse.ElapsedSeconds / duration);
        const float envelope = std::exp(-impulse.Params.DecayRate * impulse.ElapsedSeconds) * (1.0f - progress);
        const float wave = (impulse.Params.OscillationFrequencyHz > 0.0f)
                               ? std::cos(kTwoPi * impulse.Params.OscillationFrequencyHz * impulse.ElapsedSeconds)
                               : 1.0f;
        const float weight = envelope * wave;

        offset.TranslationOffset = offset.TranslationOffset + impulse.Params.TranslationOffset * weight;
        offset.RotationOffsetRadians =
            offset.RotationOffsetRadians + impulse.Params.RotationOffsetRadians * weight;
    }

    offset.RotationOffset = EulerRadiansToQuaternion(offset.RotationOffsetRadians);
    return offset;
}

CameraShakeOffset CameraShake::Update(float deltaSeconds)
{
    const float safeDt = (std::isfinite(deltaSeconds) && deltaSeconds > 0.0f) ? deltaSeconds : 0.0f;
    m_ElapsedSeconds += safeDt;

    if (m_Trauma > 0.0f)
        m_Trauma = std::max(0.0f, m_Trauma - m_Config.TraumaDecayPerSecond * safeDt);

    size_t writeIndex = 0u;
    for (size_t i = 0u; i < m_ActiveImpulseCount; ++i)
    {
        ActiveImpulse& impulse = m_Impulses[i];
        impulse.ElapsedSeconds += safeDt;
        if (impulse.ElapsedSeconds < impulse.Params.DurationSeconds)
            m_Impulses[writeIndex++] = impulse;
    }
    m_ActiveImpulseCount = writeIndex;

    return Evaluate();
}

void CameraShake::Reset()
{
    m_Trauma = 0.0f;
    m_ElapsedSeconds = 0.0f;
    m_ActiveImpulseCount = 0u;
}

} // namespace GameEngine::Camera
