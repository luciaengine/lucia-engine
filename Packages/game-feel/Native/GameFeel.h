#pragma once

#include "Mathematics/Vector3.h"
#include "Types/FlatMap.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace GameEngine::GameFeel
{

// Sanitizes a frame delta time: returns 0 for NaN, Inf, or non-positive values,
// and caps extreme spikes to keep spring/timer math strictly bounded.
float SanitizeDt(float dt);

enum class HitstopStackPolicy : std::uint8_t
{
    Extend = 0,
    Max = 1,
    Replace = 2
};

enum class GameFeelPreset : std::uint8_t
{
    CrispAction = 0,
    HeavyBrawler = 1,
    SnappyPlatformer = 2
};

struct GameFeelSettings
{
    GameFeelPreset Preset = GameFeelPreset::CrispAction;
    float HitstopMs = 65.0f;
    float HitstopRecoveryMs = 45.0f;
    float HitstopTimeScale = 0.02f;
    HitstopStackPolicy HitstopPolicy = HitstopStackPolicy::Max;
    float CoyoteMs = 110.0f;
    float BufferMs = 120.0f;
    float SpringStiffness = 260.0f;
    float SpringDamping = 20.0f;
    float MinScale = 0.45f;
    float MaxScale = 1.95f;
    float ShakeTrauma = 0.70f;
    float ShakeAmplitude = 0.25f;
    float ShakeDecayPerSecond = 2.8f;
    float ShakeFrequencyHz = 26.0f;
    float RecoilStiffness = 240.0f;
    float RecoilDamping = 22.0f;
    float FlashDurationMs = 95.0f;

    bool operator==(const GameFeelSettings&) const = default;
    void Sanitize();
};

struct GameFeelOutput
{
    float EffectiveDt = 0.0f;
    float TimeScale = 1.0f;
    float FreezeRemainingSeconds = 0.0f;
    float HitstopRemainingSeconds = 0.0f;
    bool HitstopActive = false;
    Mathematics::Vector3 VisualScale{1.0f, 1.0f, 1.0f};
    float VisualVolume = 1.0f;
    Mathematics::Vector3 RecoilOffset{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 ShakeOffset{0.0f, 0.0f, 0.0f};
    float ShakeTrauma = 0.0f;
    float ShakeIntensity = 0.0f;
    float FlashIntensity = 0.0f;
    float CoyoteRemainingSeconds = 0.0f;
    bool CanCoyoteJump = false;
};

GameFeelSettings MakePresetSettings(GameFeelPreset preset);
std::string_view PresetLabel(GameFeelPreset preset);
std::string_view HitstopStackPolicyLabel(HitstopStackPolicy policy);
float ComputeCriticalDamping(float stiffness);

// Timed freeze-frame and micro time-dilation recovery ramp driven by unscaled delta time.
class HitstopController
{
public:
    static constexpr float kMaxDurationSeconds = 2.0f;

    void Trigger(float freezeDurationSeconds,
                 float recoveryDurationSeconds = 0.0f,
                 float freezeTimeScale = 0.0f,
                 HitstopStackPolicy policy = HitstopStackPolicy::Max);

    float Tick(float unscaledDt);
    void Reset();

    bool IsActive() const { return (m_FreezeRemaining > 0.0f) || (m_RecoveryRemaining > 0.0f); }
    bool IsFrozen() const { return m_FreezeRemaining > 0.0f; }
    float GetFreezeRemainingSeconds() const { return m_FreezeRemaining; }
    float GetRecoveryRemainingSeconds() const { return m_RecoveryRemaining; }
    float GetRemainingSeconds() const { return m_FreezeRemaining + m_RecoveryRemaining; }
    float GetTimeScale() const;
    float GetLastEffectiveDt() const { return m_LastEffectiveDt; }
    float GetLastTimeScale() const { return m_LastTimeScale; }

private:
    float EvaluateTimeScale() const;

    float m_FreezeRemaining = 0.0f;
    float m_RecoveryDuration = 0.0f;
    float m_RecoveryRemaining = 0.0f;
    float m_FreezeTimeScale = 0.0f;
    float m_LastTimeScale = 1.0f;
    float m_LastEffectiveDt = 0.0f;
};

// Forgiving ledge grace window allowing a single jump shortly after leaving ground.
class CoyoteTimeTracker
{
public:
    static constexpr float kMaxGraceSeconds = 1.0f;

    void SetGraceDuration(float seconds);
    float GetGraceDuration() const { return m_GraceDuration; }

    void Update(bool isGrounded, float unscaledDt);
    bool CanJump() const;
    bool ConsumeJump();
    void Reset();

    bool IsGrounded() const { return m_IsGrounded; }
    bool WasConsumed() const { return m_Consumed; }
    float GetRemainingSeconds() const { return m_RemainingSeconds; }

private:
    float m_GraceDuration = 0.11f;
    float m_RemainingSeconds = 0.11f;
    bool m_IsGrounded = true;
    bool m_Consumed = false;
};

// Named input action buffer remembering presses shortly before readiness/landing.
class InputBuffer
{
public:
    static constexpr float kMaxWindowSeconds = 2.0f;

    void SetDefaultWindow(float seconds);
    float GetDefaultWindow() const { return m_DefaultWindow; }

    void BufferAction(std::string_view action, float windowSeconds = -1.0f);
    bool ConsumeBufferedAction(std::string_view action);
    bool HasBufferedAction(std::string_view action) const;
    float GetRemainingTime(std::string_view action) const;
    void ClearAction(std::string_view action);
    void Tick(float unscaledDt);
    void Clear();

    std::size_t Size() const { return m_Entries.Size(); }
    bool Empty() const { return m_Entries.Empty(); }

private:
    float m_DefaultWindow = 0.12f;
    FlatMap<std::string, float> m_Entries;
};

// Volume-preserving damped spring operating in logarithmic vertical stretch space
// so that scaleX * scaleY * scaleZ == 1.0 across the full safe clamp range.
class SquashStretchSpring
{
public:
    void Configure(float stiffness, float damping, float minScale = 0.45f, float maxScale = 1.95f);
    void AddImpulse(float stretchVelocityImpulse);
    void SetDeformation(float logStretch);
    Mathematics::Vector3 Tick(float dt);
    void Reset();

    Mathematics::Vector3 GetScale() const;
    float GetVolume() const;
    float GetLogStretch() const { return m_LogStretch; }
    float GetVelocity() const { return m_Velocity; }
    float GetStiffness() const { return m_Stiffness; }
    float GetDamping() const { return m_Damping; }
    float GetMinScale() const { return m_MinScale; }
    float GetMaxScale() const { return m_MaxScale; }

private:
    void ClampState();

    float m_Stiffness = 260.0f;
    float m_Damping = 20.0f;
    float m_MinScale = 0.45f;
    float m_MaxScale = 1.95f;
    float m_LogStretch = 0.0f;
    float m_Velocity = 0.0f;
};

// Unified zero-allocation-per-frame impact juice coordinator combining hitstop,
// coyote time, squash-and-stretch, directional recoil, flash envelope, and
// trauma-squared harmonic micro-shake.
class ImpactJuiceController
{
public:
    ImpactJuiceController();
    explicit ImpactJuiceController(const GameFeelSettings& settings);

    void ApplySettings(const GameFeelSettings& settings);
    void ApplyPreset(GameFeelPreset preset);
    const GameFeelSettings& GetSettings() const { return m_Settings; }

    void TriggerImpact(float strength = 1.0f,
                       const Mathematics::Vector3& direction = {0.0f, 0.0f, 0.0f},
                       float hitstopScale = 1.0f);
    void TriggerLightHit();
    void TriggerHeavyCrit();
    void TriggerJump();
    void TriggerLand(float impactSpeed = 1.0f);
    void SetGrounded(bool grounded);

    void BufferAction(std::string_view action, float windowSeconds = -1.0f);
    bool ConsumeBufferedAction(std::string_view action);

    GameFeelOutput Tick(float unscaledDt);
    GameFeelOutput Evaluate() const;
    void Reset();

    const HitstopController& GetHitstop() const { return m_Hitstop; }
    const CoyoteTimeTracker& GetCoyoteTime() const { return m_CoyoteTime; }
    const InputBuffer& GetInputBuffer() const { return m_InputBuffer; }
    const SquashStretchSpring& GetSquashStretch() const { return m_SquashStretch; }

    HitstopController& GetHitstopMutable() { return m_Hitstop; }
    CoyoteTimeTracker& GetCoyoteTimeMutable() { return m_CoyoteTime; }
    InputBuffer& GetInputBufferMutable() { return m_InputBuffer; }
    SquashStretchSpring& GetSquashStretchMutable() { return m_SquashStretch; }

private:
    void StepRecoilSpring(float dt);
    Mathematics::Vector3 EvaluateShakeOffset() const;
    float EvaluateFlashIntensity() const;

    GameFeelSettings m_Settings;
    HitstopController m_Hitstop;
    CoyoteTimeTracker m_CoyoteTime;
    InputBuffer m_InputBuffer;
    SquashStretchSpring m_SquashStretch;

    Mathematics::Vector3 m_RecoilPosition{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 m_RecoilVelocity{0.0f, 0.0f, 0.0f};

    float m_FlashDuration = 0.0f;
    float m_FlashRemaining = 0.0f;
    float m_FlashPeak = 0.0f;

    float m_ShakeTrauma = 0.0f;
    float m_ShakePhase = 0.0f;

    bool m_Grounded = true;
    float m_LastEffectiveDt = 0.0f;
};

} // namespace GameEngine::GameFeel
