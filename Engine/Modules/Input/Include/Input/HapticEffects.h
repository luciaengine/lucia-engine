#pragma once

#include "Input/InputSystem.h"
#include "Mathematics/Curve.h"

#include <cstdint>
#include <vector>

namespace GameEngine::Input
{

/// Handle identifying a playing haptic effect instance inside DualChannelHapticPlayer.
struct HapticHandle
{
    std::uint32_t Id = 0u;
    bool IsValid() const noexcept { return Id != 0u; }
    bool operator==(const HapticHandle&) const = default;
};

/// Operating mode for an adaptive trigger resistance actuator.
enum class AdaptiveTriggerMode : std::uint8_t
{
    Off = 0,
    Feedback = 1,
    Weapon = 2,
    Vibration = 3,
};

/// Hardware-independent parameters describing adaptive trigger resistance along pull travel `[0, 1]`.
struct AdaptiveTriggerParams
{
    AdaptiveTriggerMode Mode = AdaptiveTriggerMode::Off;
    float StartPosition = 0.0f;
    float EndPosition = 1.0f;
    float Strength = 0.0f;
    float FrequencyHz = 0.0f;

    /// Returns a copy with positions, strength, and frequency clamped into valid ranges.
    AdaptiveTriggerParams Clamped() const noexcept;
    bool IsActive() const noexcept;
};

/// Combined dual-channel motor intensities and adaptive trigger state sampled at a point in time.
struct HapticSample
{
    float LowFrequency = 0.0f;
    float HighFrequency = 0.0f;
    AdaptiveTriggerParams LeftTrigger{};
    AdaptiveTriggerParams RightTrigger{};

    /// Collapses dual-channel intensities to a single `[0, 1]` value for standard rumble fallback.
    float CombinedIntensity() const noexcept;
};

/// Time-varying haptic envelope driven by Mathematics::DynamicCurve channels and optional trigger resistance.
struct HapticEffectCurve
{
    float DurationSeconds = 0.25f;
    bool Looping = false;
    Math::DynamicCurve LowFrequencyCurve;
    Math::DynamicCurve HighFrequencyCurve;
    AdaptiveTriggerParams LeftTrigger{};
    AdaptiveTriggerParams RightTrigger{};
    /// Optional multiplier curves in `[0, 1]` modulating trigger strength across the effect duration.
    Math::DynamicCurve LeftTriggerStrengthCurve;
    Math::DynamicCurve RightTriggerStrengthCurve;

    /// Evaluates motor and trigger parameters at `timeSeconds`.
    HapticSample Sample(float timeSeconds) const noexcept;

    static HapticEffectCurve MakePulse(float lowFrequency, float highFrequency, float durationSeconds);
    static HapticEffectCurve MakeRamp(float startLow,
                                      float endLow,
                                      float startHigh,
                                      float endHigh,
                                      float durationSeconds);
    static HapticEffectCurve MakeImpact(float strength, float decaySeconds);
};

/// Capabilities reported by an optional hardware haptic output sink.
struct HapticHardwareCapabilities
{
    bool SupportsDualChannelRumble = false;
    bool SupportsAdaptiveTriggers = false;
};

/// Optional backend sink receiving dual-channel motor and adaptive trigger commands.
class IHapticOutputSink
{
  public:
    virtual ~IHapticOutputSink() = default;
    virtual HapticHardwareCapabilities GetCapabilities() const noexcept = 0;
    virtual void ApplyDualChannelRumble(float lowFrequency, float highFrequency) = 0;
    virtual void ApplyAdaptiveTriggers(const AdaptiveTriggerParams& left, const AdaptiveTriggerParams& right) = 0;
    virtual void Stop() = 0;
};

/// Mixes overlapping HapticEffectCurve instances and dispatches them to an optional hardware sink,
/// gracefully falling back to InputSystem::SetGamepadRumble when dual-channel or adaptive triggers are unavailable.
class DualChannelHapticPlayer
{
  public:
    HapticHandle Play(HapticEffectCurve effect, float gain = 1.0f);
    bool Stop(HapticHandle handle);
    void StopAll();

    void SetMasterGain(float gain) noexcept;
    float GetMasterGain() const noexcept { return m_MasterGain; }
    std::size_t GetActiveEffectCount() const noexcept { return m_ActiveEffects.size(); }

    /// Samples the mixed haptic output at each active instance's current playback timestamp without advancing.
    HapticSample SampleCurrent() const noexcept;

    /// Advances playback by `deltaTime` seconds, removes finished non-looping effects, and returns the mixed sample.
    HapticSample Advance(float deltaTime);

    /// Advances playback and drives `hardwareSink` if capable, otherwise falls back to `input.SetGamepadRumble()`.
    HapticSample Update(float deltaTime, InputSystem& input, IHapticOutputSink* hardwareSink = nullptr);

  private:
    struct PlayingEffect
    {
        std::uint32_t HandleId = 0u;
        HapticEffectCurve Effect;
        float Gain = 1.0f;
        float ElapsedSeconds = 0.0f;
    };

    std::vector<PlayingEffect> m_ActiveEffects;
    std::uint32_t m_NextHandleId = 1u;
    float m_MasterGain = 1.0f;
    bool m_FallbackRumbleActive = false;
    bool m_SinkActive = false;
};

} // namespace GameEngine::Input
