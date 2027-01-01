#include "GameFeel.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::GameFeel
{
namespace
{

constexpr float kMaxSafeDtSeconds = 10.0f;
constexpr float kMaxSpringIntegrationSeconds = 2.0f;
constexpr float kSpringMaxSubstepSeconds = 1.0f / 120.0f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kMaxRecoilOffset = 4.0f;
constexpr float kMaxRecoilSpeed = 40.0f;
constexpr float kMaxStretchVelocity = 18.0f;
constexpr float kMinAllowedScale = 0.25f;
constexpr float kMaxAllowedScale = 4.0f;
constexpr float kPhaseWrapRadians = 1000.0f * kTwoPi;

float ClampFinite(float value, float low, float high, float fallback)
{
    if (!std::isfinite(value))
        return fallback;
    return std::clamp(value, low, high);
}

float SmoothStep01(float t)
{
    const float c = std::clamp(t, 0.0f, 1.0f);
    return c * c * (3.0f - 2.0f * c);
}

Mathematics::Vector3 ClampVectorMagnitude(const Mathematics::Vector3& vec, float maxLength)
{
    if (!std::isfinite(vec.x) || !std::isfinite(vec.y) || !std::isfinite(vec.z))
        return Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    const float lengthSq = vec.LengthSquared();
    const float maxSq = maxLength * maxLength;
    if (lengthSq <= maxSq || lengthSq <= 0.0f)
        return vec;
    return vec * (maxLength / std::sqrt(lengthSq));
}

} // namespace

float SanitizeDt(float dt)
{
    if (!std::isfinite(dt) || dt <= 0.0f)
        return 0.0f;
    return std::min(dt, kMaxSafeDtSeconds);
}

float ComputeCriticalDamping(float stiffness)
{
    const float safeStiffness = ClampFinite(stiffness, 1.0f, 2000.0f, 260.0f);
    return 2.0f * std::sqrt(safeStiffness);
}

std::string_view PresetLabel(GameFeelPreset preset)
{
    switch (preset)
    {
    case GameFeelPreset::CrispAction:
        return "Crisp Action";
    case GameFeelPreset::HeavyBrawler:
        return "Heavy Brawler";
    case GameFeelPreset::SnappyPlatformer:
        return "Snappy Platformer";
    }
    return "Crisp Action";
}

std::string_view HitstopStackPolicyLabel(HitstopStackPolicy policy)
{
    switch (policy)
    {
    case HitstopStackPolicy::Extend:
        return "Extend";
    case HitstopStackPolicy::Max:
        return "Max";
    case HitstopStackPolicy::Replace:
        return "Replace";
    }
    return "Max";
}

GameFeelSettings MakePresetSettings(GameFeelPreset preset)
{
    GameFeelSettings s;
    s.Preset = preset;

    switch (preset)
    {
    case GameFeelPreset::CrispAction:
        s.HitstopMs = 65.0f;
        s.HitstopRecoveryMs = 45.0f;
        s.HitstopTimeScale = 0.02f;
        s.HitstopPolicy = HitstopStackPolicy::Max;
        s.CoyoteMs = 110.0f;
        s.BufferMs = 120.0f;
        s.SpringStiffness = 260.0f;
        s.SpringDamping = 20.0f;
        s.MinScale = 0.45f;
        s.MaxScale = 1.95f;
        s.ShakeTrauma = 0.70f;
        s.ShakeAmplitude = 0.25f;
        s.ShakeDecayPerSecond = 2.8f;
        s.ShakeFrequencyHz = 26.0f;
        s.RecoilStiffness = 240.0f;
        s.RecoilDamping = 22.0f;
        s.FlashDurationMs = 95.0f;
        break;
    case GameFeelPreset::HeavyBrawler:
        s.HitstopMs = 115.0f;
        s.HitstopRecoveryMs = 80.0f;
        s.HitstopTimeScale = 0.0f;
        s.HitstopPolicy = HitstopStackPolicy::Extend;
        s.CoyoteMs = 80.0f;
        s.BufferMs = 150.0f;
        s.SpringStiffness = 190.0f;
        s.SpringDamping = 14.0f;
        s.MinScale = 0.40f;
        s.MaxScale = 2.05f;
        s.ShakeTrauma = 0.95f;
        s.ShakeAmplitude = 0.42f;
        s.ShakeDecayPerSecond = 1.9f;
        s.ShakeFrequencyHz = 21.0f;
        s.RecoilStiffness = 180.0f;
        s.RecoilDamping = 16.0f;
        s.FlashDurationMs = 135.0f;
        break;
    case GameFeelPreset::SnappyPlatformer:
        s.HitstopMs = 35.0f;
        s.HitstopRecoveryMs = 25.0f;
        s.HitstopTimeScale = 0.08f;
        s.HitstopPolicy = HitstopStackPolicy::Replace;
        s.CoyoteMs = 145.0f;
        s.BufferMs = 140.0f;
        s.SpringStiffness = 380.0f;
        s.SpringDamping = 24.0f;
        s.MinScale = 0.50f;
        s.MaxScale = 1.85f;
        s.ShakeTrauma = 0.45f;
        s.ShakeAmplitude = 0.14f;
        s.ShakeDecayPerSecond = 3.8f;
        s.ShakeFrequencyHz = 32.0f;
        s.RecoilStiffness = 340.0f;
        s.RecoilDamping = 28.0f;
        s.FlashDurationMs = 60.0f;
        break;
    }

    s.Sanitize();
    return s;
}

void GameFeelSettings::Sanitize()
{
    if (static_cast<std::uint8_t>(Preset) > static_cast<std::uint8_t>(GameFeelPreset::SnappyPlatformer))
        Preset = GameFeelPreset::CrispAction;
    if (static_cast<std::uint8_t>(HitstopPolicy) > static_cast<std::uint8_t>(HitstopStackPolicy::Replace))
        HitstopPolicy = HitstopStackPolicy::Max;

    HitstopMs = ClampFinite(HitstopMs, 0.0f, 500.0f, 65.0f);
    HitstopRecoveryMs = ClampFinite(HitstopRecoveryMs, 0.0f, 500.0f, 45.0f);
    HitstopTimeScale = ClampFinite(HitstopTimeScale, 0.0f, 1.0f, 0.02f);
    CoyoteMs = ClampFinite(CoyoteMs, 0.0f, 500.0f, 110.0f);
    BufferMs = ClampFinite(BufferMs, 0.0f, 500.0f, 120.0f);
    SpringStiffness = ClampFinite(SpringStiffness, 10.0f, 1200.0f, 260.0f);
    SpringDamping = ClampFinite(SpringDamping, 0.5f, 120.0f, 20.0f);
    MinScale = ClampFinite(MinScale, kMinAllowedScale, 0.95f, 0.45f);
    MaxScale = ClampFinite(MaxScale, 1.05f, kMaxAllowedScale, 1.95f);
    if (MinScale > MaxScale)
    {
        MinScale = 0.45f;
        MaxScale = 1.95f;
    }
    ShakeTrauma = ClampFinite(ShakeTrauma, 0.0f, 1.0f, 0.70f);
    ShakeAmplitude = ClampFinite(ShakeAmplitude, 0.0f, 2.0f, 0.25f);
    ShakeDecayPerSecond = ClampFinite(ShakeDecayPerSecond, 0.1f, 20.0f, 2.8f);
    ShakeFrequencyHz = ClampFinite(ShakeFrequencyHz, 1.0f, 90.0f, 26.0f);
    RecoilStiffness = ClampFinite(RecoilStiffness, 10.0f, 1200.0f, 240.0f);
    RecoilDamping = ClampFinite(RecoilDamping, 0.5f, 120.0f, 22.0f);
    FlashDurationMs = ClampFinite(FlashDurationMs, 0.0f, 500.0f, 95.0f);
}

// ============================================================================
// HitstopController
// ============================================================================

void HitstopController::Trigger(float freezeDurationSeconds,
                                float recoveryDurationSeconds,
                                float freezeTimeScale,
                                HitstopStackPolicy policy)
{
    const float freeze = ClampFinite(freezeDurationSeconds, 0.0f, kMaxDurationSeconds, 0.0f);
    const float recovery = ClampFinite(recoveryDurationSeconds, 0.0f, kMaxDurationSeconds, 0.0f);
    const float targetScale = ClampFinite(freezeTimeScale, 0.0f, 1.0f, 0.0f);

    if (freeze <= 0.0f && recovery <= 0.0f)
        return;

    const bool wasActive = IsActive();

    switch (policy)
    {
    case HitstopStackPolicy::Extend:
        m_FreezeRemaining = std::min(m_FreezeRemaining + freeze, kMaxDurationSeconds);
        m_RecoveryDuration = std::max(m_RecoveryDuration, recovery);
        m_RecoveryRemaining = m_RecoveryDuration;
        m_FreezeTimeScale = wasActive ? std::min(m_FreezeTimeScale, targetScale) : targetScale;
        break;
    case HitstopStackPolicy::Max:
        if (freeze >= m_FreezeRemaining)
        {
            m_FreezeRemaining = freeze;
            m_FreezeTimeScale = wasActive ? std::min(m_FreezeTimeScale, targetScale) : targetScale;
        }
        if (recovery >= m_RecoveryRemaining)
        {
            m_RecoveryDuration = recovery;
            m_RecoveryRemaining = recovery;
        }
        break;
    case HitstopStackPolicy::Replace:
        m_FreezeRemaining = freeze;
        m_RecoveryDuration = recovery;
        m_RecoveryRemaining = recovery;
        m_FreezeTimeScale = targetScale;
        break;
    }

    m_LastTimeScale = EvaluateTimeScale();
}

float HitstopController::Tick(float unscaledDt)
{
    const float safeDt = SanitizeDt(unscaledDt);
    const float stepScale = EvaluateTimeScale();

    if (safeDt > 0.0f)
    {
        float remainingStep = safeDt;
        if (m_FreezeRemaining > 0.0f)
        {
            const float consumed = std::min(m_FreezeRemaining, remainingStep);
            m_FreezeRemaining -= consumed;
            remainingStep -= consumed;
        }
        if (remainingStep > 0.0f && m_RecoveryRemaining > 0.0f)
        {
            m_RecoveryRemaining = std::max(0.0f, m_RecoveryRemaining - remainingStep);
        }
        if (m_FreezeRemaining <= 0.0f && m_RecoveryRemaining <= 0.0f)
        {
            m_FreezeRemaining = 0.0f;
            m_RecoveryRemaining = 0.0f;
            m_RecoveryDuration = 0.0f;
        }
    }

    m_LastTimeScale = stepScale;
    m_LastEffectiveDt = safeDt * stepScale;
    return m_LastEffectiveDt;
}

void HitstopController::Reset()
{
    m_FreezeRemaining = 0.0f;
    m_RecoveryDuration = 0.0f;
    m_RecoveryRemaining = 0.0f;
    m_FreezeTimeScale = 0.0f;
    m_LastTimeScale = 1.0f;
    m_LastEffectiveDt = 0.0f;
}

float HitstopController::GetTimeScale() const
{
    return EvaluateTimeScale();
}

float HitstopController::EvaluateTimeScale() const
{
    if (m_FreezeRemaining > 0.0f)
        return m_FreezeTimeScale;
    if (m_RecoveryRemaining > 0.0f && m_RecoveryDuration > 0.0f)
    {
        const float progress = 1.0f - (m_RecoveryRemaining / m_RecoveryDuration);
        const float eased = SmoothStep01(progress);
        return m_FreezeTimeScale + (1.0f - m_FreezeTimeScale) * eased;
    }
    return 1.0f;
}

// ============================================================================
// CoyoteTimeTracker
// ============================================================================

void CoyoteTimeTracker::SetGraceDuration(float seconds)
{
    m_GraceDuration = ClampFinite(seconds, 0.0f, kMaxGraceSeconds, 0.11f);
    if (m_IsGrounded)
        m_RemainingSeconds = m_GraceDuration;
    else
        m_RemainingSeconds = std::min(m_RemainingSeconds, m_GraceDuration);
}

void CoyoteTimeTracker::Update(bool isGrounded, float unscaledDt)
{
    const float safeDt = SanitizeDt(unscaledDt);
    m_IsGrounded = isGrounded;

    if (isGrounded)
    {
        m_RemainingSeconds = m_GraceDuration;
        m_Consumed = false;
        return;
    }

    if (!m_Consumed && m_RemainingSeconds > 0.0f)
        m_RemainingSeconds = std::max(0.0f, m_RemainingSeconds - safeDt);
}

bool CoyoteTimeTracker::CanJump() const
{
    return m_IsGrounded || (!m_Consumed && m_RemainingSeconds > 0.0f);
}

bool CoyoteTimeTracker::ConsumeJump()
{
    if (!CanJump())
        return false;
    m_Consumed = true;
    m_RemainingSeconds = 0.0f;
    m_IsGrounded = false;
    return true;
}

void CoyoteTimeTracker::Reset()
{
    m_IsGrounded = true;
    m_Consumed = false;
    m_RemainingSeconds = m_GraceDuration;
}

// ============================================================================
// InputBuffer
// ============================================================================

void InputBuffer::SetDefaultWindow(float seconds)
{
    m_DefaultWindow = ClampFinite(seconds, 0.0f, kMaxWindowSeconds, 0.12f);
}

void InputBuffer::BufferAction(std::string_view action, float windowSeconds)
{
    if (action.empty())
        return;

    const float window = (windowSeconds >= 0.0f)
        ? ClampFinite(windowSeconds, 0.0f, kMaxWindowSeconds, m_DefaultWindow)
        : m_DefaultWindow;
    if (window <= 0.0f)
        return;

    const std::string key(action);
    if (float* existing = m_Entries.Find(key))
    {
        *existing = std::max(*existing, window);
        return;
    }
    m_Entries.InsertOrAssign(key, window);
}

bool InputBuffer::ConsumeBufferedAction(std::string_view action)
{
    if (action.empty())
        return false;
    const std::string key(action);
    const float* remaining = m_Entries.Find(key);
    if (!remaining || *remaining <= 0.0f)
        return false;
    m_Entries.Erase(key);
    return true;
}

bool InputBuffer::HasBufferedAction(std::string_view action) const
{
    if (action.empty())
        return false;
    const std::string key(action);
    const float* remaining = m_Entries.Find(key);
    return remaining != nullptr && *remaining > 0.0f;
}

float InputBuffer::GetRemainingTime(std::string_view action) const
{
    if (action.empty())
        return 0.0f;
    const std::string key(action);
    const float* remaining = m_Entries.Find(key);
    return remaining ? std::max(0.0f, *remaining) : 0.0f;
}

void InputBuffer::ClearAction(std::string_view action)
{
    if (action.empty())
        return;
    const std::string key(action);
    m_Entries.Erase(key);
}

void InputBuffer::Tick(float unscaledDt)
{
    const float safeDt = SanitizeDt(unscaledDt);
    if (safeDt <= 0.0f)
        return;

    m_Entries.EraseIf([safeDt](const std::string&, float& remaining) {
        remaining -= safeDt;
        return remaining <= 0.0f;
    });
}

void InputBuffer::Clear()
{
    m_Entries.Clear();
}

// ============================================================================
// SquashStretchSpring
// ============================================================================

void SquashStretchSpring::Configure(float stiffness, float damping, float minScale, float maxScale)
{
    m_Stiffness = ClampFinite(stiffness, 1.0f, 2000.0f, 260.0f);
    m_Damping = ClampFinite(damping, 0.0f, 200.0f, 20.0f);
    m_MinScale = ClampFinite(minScale, kMinAllowedScale, 0.95f, 0.45f);
    m_MaxScale = ClampFinite(maxScale, 1.05f, kMaxAllowedScale, 1.95f);
    if (m_MinScale > m_MaxScale)
    {
        m_MinScale = 0.45f;
        m_MaxScale = 1.95f;
    }
    ClampState();
}

void SquashStretchSpring::AddImpulse(float stretchVelocityImpulse)
{
    if (!std::isfinite(stretchVelocityImpulse))
        return;
    m_Velocity = std::clamp(m_Velocity + stretchVelocityImpulse, -kMaxStretchVelocity, kMaxStretchVelocity);
}

void SquashStretchSpring::SetDeformation(float logStretch)
{
    if (!std::isfinite(logStretch))
        return;
    m_LogStretch = logStretch;
    ClampState();
}

Mathematics::Vector3 SquashStretchSpring::Tick(float dt)
{
    const float safeDt = std::min(SanitizeDt(dt), kMaxSpringIntegrationSeconds);
    if (safeDt > 0.0f)
    {
        float remaining = safeDt;
        while (remaining > 0.0f)
        {
            const float step = std::min(remaining, kSpringMaxSubstepSeconds);
            const float accel = -m_Stiffness * m_LogStretch - m_Damping * m_Velocity;
            m_Velocity += accel * step;
            m_LogStretch += m_Velocity * step;
            ClampState();
            remaining -= step;
        }
    }
    return GetScale();
}

void SquashStretchSpring::Reset()
{
    m_LogStretch = 0.0f;
    m_Velocity = 0.0f;
}

Mathematics::Vector3 SquashStretchSpring::GetScale() const
{
    const float scaleY = std::exp(m_LogStretch);
    const float lateral = std::exp(-0.5f * m_LogStretch);
    return Mathematics::Vector3(lateral, scaleY, lateral);
}

float SquashStretchSpring::GetVolume() const
{
    const Mathematics::Vector3 s = GetScale();
    return s.x * s.y * s.z;
}

void SquashStretchSpring::ClampState()
{
    const float minLog = std::log(m_MinScale);
    const float maxLog = std::log(m_MaxScale);
    if (!std::isfinite(m_LogStretch))
        m_LogStretch = 0.0f;
    if (!std::isfinite(m_Velocity))
        m_Velocity = 0.0f;

    if (m_LogStretch < minLog)
    {
        m_LogStretch = minLog;
        if (m_Velocity < 0.0f)
            m_Velocity = 0.0f;
    }
    else if (m_LogStretch > maxLog)
    {
        m_LogStretch = maxLog;
        if (m_Velocity > 0.0f)
            m_Velocity = 0.0f;
    }
}

// ============================================================================
// ImpactJuiceController
// ============================================================================

ImpactJuiceController::ImpactJuiceController()
{
    ApplySettings(MakePresetSettings(GameFeelPreset::CrispAction));
}

ImpactJuiceController::ImpactJuiceController(const GameFeelSettings& settings)
{
    ApplySettings(settings);
}

void ImpactJuiceController::ApplySettings(const GameFeelSettings& settings)
{
    m_Settings = settings;
    m_Settings.Sanitize();

    m_CoyoteTime.SetGraceDuration(m_Settings.CoyoteMs * 0.001f);
    m_InputBuffer.SetDefaultWindow(m_Settings.BufferMs * 0.001f);
    m_SquashStretch.Configure(m_Settings.SpringStiffness,
                              m_Settings.SpringDamping,
                              m_Settings.MinScale,
                              m_Settings.MaxScale);
}

void ImpactJuiceController::ApplyPreset(GameFeelPreset preset)
{
    ApplySettings(MakePresetSettings(preset));
}

void ImpactJuiceController::TriggerImpact(float strength,
                                          const Mathematics::Vector3& direction,
                                          float hitstopScale)
{
    const float safeStrength = ClampFinite(strength, 0.0f, 3.0f, 1.0f);
    const float safeHitstopScale = ClampFinite(hitstopScale, 0.0f, 3.0f, 1.0f);
    if (safeStrength <= 0.0f)
        return;

    const float freezeSeconds = (m_Settings.HitstopMs * 0.001f) * safeHitstopScale;
    const float recoverySeconds = (m_Settings.HitstopRecoveryMs * 0.001f) * safeHitstopScale;
    if (freezeSeconds > 0.0f || recoverySeconds > 0.0f)
    {
        m_Hitstop.Trigger(freezeSeconds, recoverySeconds, m_Settings.HitstopTimeScale, m_Settings.HitstopPolicy);
    }

    // Impact squashes vertically and expands horizontally.
    m_SquashStretch.AddImpulse(-3.6f * safeStrength);

    // Directional recoil impulse along normalized impact direction (or negative X if zero).
    const Mathematics::Vector3 dir = direction.NormalizeOr(Mathematics::Vector3(-1.0f, 0.15f, 0.0f).Normalize());
    m_RecoilVelocity = ClampVectorMagnitude(m_RecoilVelocity + dir * (4.5f * safeStrength), kMaxRecoilSpeed);

    // Flash envelope.
    const float flashSeconds = m_Settings.FlashDurationMs * 0.001f;
    if (flashSeconds > 0.0f)
    {
        m_FlashDuration = flashSeconds;
        m_FlashRemaining = flashSeconds;
        m_FlashPeak = std::clamp(0.75f * safeStrength, 0.0f, 1.0f);
    }

    // Trauma-squared shake accumulator.
    m_ShakeTrauma = std::clamp(m_ShakeTrauma + m_Settings.ShakeTrauma * 0.75f * safeStrength, 0.0f, 1.0f);
}

void ImpactJuiceController::TriggerLightHit()
{
    TriggerImpact(0.55f, Mathematics::Vector3(-1.0f, 0.1f, 0.0f), 0.55f);
}

void ImpactJuiceController::TriggerHeavyCrit()
{
    TriggerImpact(1.35f, Mathematics::Vector3(-1.0f, 0.25f, 0.0f), 1.35f);
}

void ImpactJuiceController::TriggerJump()
{
    m_CoyoteTime.ConsumeJump();
    m_Grounded = false;
    m_SquashStretch.AddImpulse(4.8f);
    m_RecoilVelocity = ClampVectorMagnitude(m_RecoilVelocity + Mathematics::Vector3(0.0f, 1.2f, 0.0f), kMaxRecoilSpeed);
}

void ImpactJuiceController::TriggerLand(float impactSpeed)
{
    const float safeSpeed = ClampFinite(impactSpeed, 0.1f, 3.0f, 1.0f);
    m_Grounded = true;
    m_CoyoteTime.Update(true, 0.0f);
    m_SquashStretch.AddImpulse(-4.2f * safeSpeed);
    m_ShakeTrauma = std::clamp(m_ShakeTrauma + 0.22f * m_Settings.ShakeTrauma * safeSpeed, 0.0f, 1.0f);
}

void ImpactJuiceController::SetGrounded(bool grounded)
{
    m_Grounded = grounded;
    m_CoyoteTime.Update(grounded, 0.0f);
}

void ImpactJuiceController::BufferAction(std::string_view action, float windowSeconds)
{
    m_InputBuffer.BufferAction(action, windowSeconds);
}

bool ImpactJuiceController::ConsumeBufferedAction(std::string_view action)
{
    return m_InputBuffer.ConsumeBufferedAction(action);
}

GameFeelOutput ImpactJuiceController::Tick(float unscaledDt)
{
    const float safeDt = SanitizeDt(unscaledDt);

    const float effectiveDt = m_Hitstop.Tick(safeDt);
    m_LastEffectiveDt = effectiveDt;

    m_CoyoteTime.Update(m_Grounded, safeDt);
    m_InputBuffer.Tick(safeDt);

    // Visual springs and shake run in unscaled time so hitstop feels alive and tense.
    m_SquashStretch.Tick(safeDt);
    StepRecoilSpring(safeDt);

    if (safeDt > 0.0f)
    {
        if (m_FlashRemaining > 0.0f)
            m_FlashRemaining = std::max(0.0f, m_FlashRemaining - safeDt);

        if (m_ShakeTrauma > 0.0f)
        {
            m_ShakeTrauma = std::max(0.0f, m_ShakeTrauma - m_Settings.ShakeDecayPerSecond * safeDt);
            m_ShakePhase += safeDt * m_Settings.ShakeFrequencyHz * kTwoPi;
            if (m_ShakePhase > kPhaseWrapRadians)
                m_ShakePhase = std::fmod(m_ShakePhase, kPhaseWrapRadians);
        }
    }

    return Evaluate();
}

GameFeelOutput ImpactJuiceController::Evaluate() const
{
    GameFeelOutput out;
    out.EffectiveDt = m_LastEffectiveDt;
    out.TimeScale = m_Hitstop.GetTimeScale();
    out.FreezeRemainingSeconds = m_Hitstop.GetFreezeRemainingSeconds();
    out.HitstopRemainingSeconds = m_Hitstop.GetRemainingSeconds();
    out.HitstopActive = m_Hitstop.IsActive();
    out.VisualScale = m_SquashStretch.GetScale();
    out.VisualVolume = m_SquashStretch.GetVolume();
    out.RecoilOffset = m_RecoilPosition;
    out.ShakeTrauma = m_ShakeTrauma;
    out.ShakeIntensity = m_ShakeTrauma * m_ShakeTrauma;
    out.ShakeOffset = EvaluateShakeOffset();
    out.FlashIntensity = EvaluateFlashIntensity();
    out.CoyoteRemainingSeconds = m_CoyoteTime.GetRemainingSeconds();
    out.CanCoyoteJump = m_CoyoteTime.CanJump();
    return out;
}

void ImpactJuiceController::Reset()
{
    m_Hitstop.Reset();
    m_CoyoteTime.Reset();
    m_InputBuffer.Clear();
    m_SquashStretch.Reset();
    m_RecoilPosition = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    m_RecoilVelocity = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    m_FlashDuration = 0.0f;
    m_FlashRemaining = 0.0f;
    m_FlashPeak = 0.0f;
    m_ShakeTrauma = 0.0f;
    m_ShakePhase = 0.0f;
    m_Grounded = true;
    m_LastEffectiveDt = 0.0f;
}

void ImpactJuiceController::StepRecoilSpring(float dt)
{
    const float safeDt = std::min(SanitizeDt(dt), kMaxSpringIntegrationSeconds);
    if (safeDt <= 0.0f)
        return;

    float remaining = safeDt;
    while (remaining > 0.0f)
    {
        const float step = std::min(remaining, kSpringMaxSubstepSeconds);
        const Mathematics::Vector3 accel =
            m_RecoilPosition * (-m_Settings.RecoilStiffness) - m_RecoilVelocity * m_Settings.RecoilDamping;
        m_RecoilVelocity = ClampVectorMagnitude(m_RecoilVelocity + accel * step, kMaxRecoilSpeed);
        m_RecoilPosition = ClampVectorMagnitude(m_RecoilPosition + m_RecoilVelocity * step, kMaxRecoilOffset);
        remaining -= step;
    }
}

Mathematics::Vector3 ImpactJuiceController::EvaluateShakeOffset() const
{
    if (m_ShakeTrauma <= 0.0f || m_Settings.ShakeAmplitude <= 0.0f)
        return Mathematics::Vector3(0.0f, 0.0f, 0.0f);

    const float p = m_ShakePhase;
    // Normalized multi-harmonic noise: absolute weight sum == 1.0 per axis, strictly bounded in [-1, 1].
    const float nx = 0.55f * std::sin(p * 1.000f + 0.13f) +
                     0.30f * std::sin(p * 2.137f + 1.41f) +
                     0.15f * std::sin(p * 3.719f + 2.83f);
    const float ny = 0.55f * std::sin(p * 1.193f + 2.07f) +
                     0.30f * std::sin(p * 2.411f + 0.77f) +
                     0.15f * std::sin(p * 3.917f + 4.19f);
    const float nz = 0.55f * std::sin(p * 0.877f + 3.51f) +
                     0.30f * std::sin(p * 1.973f + 2.29f) +
                     0.15f * std::sin(p * 3.313f + 0.91f);

    const float magnitude = (m_ShakeTrauma * m_ShakeTrauma) * m_Settings.ShakeAmplitude;
    return Mathematics::Vector3(nx * magnitude, ny * magnitude, nz * magnitude);
}

float ImpactJuiceController::EvaluateFlashIntensity() const
{
    if (m_FlashRemaining <= 0.0f || m_FlashDuration <= 0.0f)
        return 0.0f;
    const float t = std::clamp(m_FlashRemaining / m_FlashDuration, 0.0f, 1.0f);
    return t * t * m_FlashPeak;
}

} // namespace GameEngine::GameFeel
