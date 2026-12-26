#pragma once

#include "Core/EngineAPI.h"
#include "Engine/Camera/VirtualCameraRig.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace GameEngine::Camera
{

enum class CameraShakeFalloff : uint8_t
{
    Quadratic = 0,
    Cubic
};

struct CameraShakeConfig
{
    float TraumaDecayPerSecond = 1.6f;
    float NoiseFrequency = 22.0f;
    uint32_t NoiseOctaves = 3u;
    float Lacunarity = 2.0f;
    float Persistence = 0.5f;
    uint32_t Seed = 1337u;
    Mathematics::Vector3 MaxTranslationOffset{0.35f, 0.35f, 0.15f};
    Mathematics::Vector3 MaxRotationOffsetRadians{0.035f, 0.035f, 0.07f};
    CameraShakeFalloff Falloff = CameraShakeFalloff::Quadratic;
};

struct CameraShakeImpulse
{
    Mathematics::Vector3 TranslationOffset{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 RotationOffsetRadians{0.0f, 0.0f, 0.0f};
    float DurationSeconds = 0.25f;
    float DecayRate = 12.0f;
    float OscillationFrequencyHz = 0.0f;
};

struct CameraShakeOffset
{
    Mathematics::Vector3 TranslationOffset{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 RotationOffsetRadians{0.0f, 0.0f, 0.0f};
    Mathematics::Quaternion RotationOffset = Mathematics::Quaternion::Identity();
    float Trauma = 0.0f;
    float Intensity = 0.0f;

    /// Applies the shake offset in the base camera's local frame.
    GE_API CameraPose ApplyToPose(const CameraPose& basePose) const;
};

/// Trauma-based camera shake with coherent multi-octave gradient noise and a fixed-capacity directional impulse queue.
class CameraShake
{
  public:
    static constexpr size_t kMaxActiveImpulses = 32u;

    GE_API explicit CameraShake(const CameraShakeConfig& config = {});

    GE_API void SetConfig(const CameraShakeConfig& config);
    GE_API const CameraShakeConfig& GetConfig() const { return m_Config; }

    /// Adds trauma in [0, 1], clamped to [0, 1]. Non-positive or non-finite values are ignored.
    GE_API void AddTrauma(float amount);
    GE_API void SetTrauma(float trauma);

    /// Queues a directional impulse recoil/hit-kick with optional oscillation. Zero heap allocation.
    GE_API void AddDirectionalImpulse(const Mathematics::Vector3& translationOffset,
                                      float durationSeconds = 0.25f,
                                      float decayRate = 12.0f,
                                      float oscillationFrequencyHz = 0.0f);

    /// Queues a full translational + angular impulse. If full, replaces the weakest active impulse.
    GE_API void AddImpulse(const CameraShakeImpulse& impulse);

    /// Advances trauma decay, noise time, and active impulses, returning the combined camera offset.
    GE_API CameraShakeOffset Update(float deltaSeconds);

    /// Evaluates the current camera shake offset without advancing time.
    GE_API CameraShakeOffset Evaluate() const;

    GE_API void Reset();

    GE_API float GetTrauma() const { return m_Trauma; }
    GE_API size_t GetActiveImpulseCount() const { return m_ActiveImpulseCount; }

  private:
    struct ActiveImpulse
    {
        CameraShakeImpulse Params{};
        float ElapsedSeconds = 0.0f;
        float PeakWeight = 0.0f;
    };

    float ComputeIntensity(float trauma) const;
    float SampleNoiseChannel(float time, uint32_t channelIndex) const;

    CameraShakeConfig m_Config{};
    std::array<ActiveImpulse, kMaxActiveImpulses> m_Impulses{};
    size_t m_ActiveImpulseCount = 0u;
    float m_Trauma = 0.0f;
    float m_ElapsedSeconds = 0.0f;
};

} // namespace GameEngine::Camera
