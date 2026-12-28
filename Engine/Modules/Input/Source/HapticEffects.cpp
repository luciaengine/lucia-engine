#include "Input/HapticEffects.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Input
{

namespace
{

float SafeClamp01(float value) noexcept
{
    return std::isfinite(value) ? Math::Clamp01(value) : 0.0f;
}

float SampleCurve01(const Math::DynamicCurve& curve, float normalizedTime, float defaultValue) noexcept
{
    if (curve.Keys.empty())
        return defaultValue;
    return SafeClamp01(curve.Evaluate(normalizedTime));
}

AdaptiveTriggerParams ModulateTrigger(const AdaptiveTriggerParams& base,
                                      const Math::DynamicCurve& strengthCurve,
                                      float normalizedTime) noexcept
{
    AdaptiveTriggerParams result = base.Clamped();
    if (!strengthCurve.Keys.empty())
        result.Strength = SafeClamp01(result.Strength * SampleCurve01(strengthCurve, normalizedTime, 1.0f));
    return result;
}

void BlendTrigger(AdaptiveTriggerParams& target, const AdaptiveTriggerParams& candidate) noexcept
{
    if (!candidate.IsActive())
        return;
    if (!target.IsActive() || candidate.Strength >= target.Strength)
        target = candidate;
}

} // namespace

AdaptiveTriggerParams AdaptiveTriggerParams::Clamped() const noexcept
{
    AdaptiveTriggerParams out = *this;
    out.StartPosition = SafeClamp01(out.StartPosition);
    out.EndPosition = SafeClamp01(out.EndPosition);
    if (out.EndPosition < out.StartPosition)
        out.EndPosition = out.StartPosition;
    out.Strength = SafeClamp01(out.Strength);
    out.FrequencyHz = std::isfinite(out.FrequencyHz) ? std::clamp(out.FrequencyHz, 0.0f, 255.0f) : 0.0f;
    return out;
}

bool AdaptiveTriggerParams::IsActive() const noexcept
{
    return Mode != AdaptiveTriggerMode::Off && Strength > 0.0f;
}

float HapticSample::CombinedIntensity() const noexcept
{
    return SafeClamp01(std::max(LowFrequency, HighFrequency));
}

HapticSample HapticEffectCurve::Sample(float timeSeconds) const noexcept
{
    HapticSample sample;
    if (!std::isfinite(timeSeconds) || !std::isfinite(DurationSeconds) || DurationSeconds <= 0.0f)
        return sample;

    if (!Looping && timeSeconds > DurationSeconds)
        return sample;

    const float clampedTime = Looping ? Math::Wrap(timeSeconds, DurationSeconds) : std::max(timeSeconds, 0.0f);
    const float normalizedTime = Math::Clamp01(clampedTime / DurationSeconds);

    sample.LowFrequency = SampleCurve01(LowFrequencyCurve, normalizedTime, 0.0f);
    sample.HighFrequency = SampleCurve01(HighFrequencyCurve, normalizedTime, 0.0f);
    sample.LeftTrigger = ModulateTrigger(LeftTrigger, LeftTriggerStrengthCurve, normalizedTime);
    sample.RightTrigger = ModulateTrigger(RightTrigger, RightTriggerStrengthCurve, normalizedTime);
    return sample;
}

HapticEffectCurve HapticEffectCurve::MakePulse(float lowFrequency, float highFrequency, float durationSeconds)
{
    const float low = SafeClamp01(lowFrequency);
    const float high = SafeClamp01(highFrequency);
    HapticEffectCurve curve;
    curve.DurationSeconds = std::max(durationSeconds, 0.0f);
    curve.LowFrequencyCurve.Keys = {
        Math::CurveKey{0.0f, low, 0.0f, 0.0f, Math::CurveInterp::Step, Math::CurveTangentMode::Flat},
        Math::CurveKey{1.0f, low, 0.0f, 0.0f, Math::CurveInterp::Step, Math::CurveTangentMode::Flat},
    };
    curve.HighFrequencyCurve.Keys = {
        Math::CurveKey{0.0f, high, 0.0f, 0.0f, Math::CurveInterp::Step, Math::CurveTangentMode::Flat},
        Math::CurveKey{1.0f, high, 0.0f, 0.0f, Math::CurveInterp::Step, Math::CurveTangentMode::Flat},
    };
    return curve;
}

HapticEffectCurve HapticEffectCurve::MakeRamp(float startLow,
                                              float endLow,
                                              float startHigh,
                                              float endHigh,
                                              float durationSeconds)
{
    HapticEffectCurve curve;
    curve.DurationSeconds = std::max(durationSeconds, 0.0f);
    curve.LowFrequencyCurve.Keys = {
        Math::CurveKey{0.0f, SafeClamp01(startLow), 0.0f, 0.0f, Math::CurveInterp::Linear, Math::CurveTangentMode::Auto},
        Math::CurveKey{1.0f, SafeClamp01(endLow), 0.0f, 0.0f, Math::CurveInterp::Linear, Math::CurveTangentMode::Auto},
    };
    curve.HighFrequencyCurve.Keys = {
        Math::CurveKey{0.0f, SafeClamp01(startHigh), 0.0f, 0.0f, Math::CurveInterp::Linear, Math::CurveTangentMode::Auto},
        Math::CurveKey{1.0f, SafeClamp01(endHigh), 0.0f, 0.0f, Math::CurveInterp::Linear, Math::CurveTangentMode::Auto},
    };
    return curve;
}

HapticEffectCurve HapticEffectCurve::MakeImpact(float strength, float decaySeconds)
{
    const float peak = SafeClamp01(strength);
    HapticEffectCurve curve;
    curve.DurationSeconds = std::max(decaySeconds, 0.0f);
    curve.LowFrequencyCurve.Keys = {
        Math::CurveKey{0.0f, peak, 0.0f, -peak * 2.0f, Math::CurveInterp::Smooth, Math::CurveTangentMode::Broken},
        Math::CurveKey{1.0f, 0.0f, 0.0f, 0.0f, Math::CurveInterp::Smooth, Math::CurveTangentMode::Flat},
    };
    curve.HighFrequencyCurve.Keys = {
        Math::CurveKey{0.0f, peak * 0.6f, 0.0f, -peak * 2.0f, Math::CurveInterp::Linear, Math::CurveTangentMode::Auto},
        Math::CurveKey{0.4f, 0.0f, 0.0f, 0.0f, Math::CurveInterp::Linear, Math::CurveTangentMode::Auto},
    };
    return curve;
}

HapticHandle DualChannelHapticPlayer::Play(HapticEffectCurve effect, float gain)
{
    if (!std::isfinite(effect.DurationSeconds) || effect.DurationSeconds <= 0.0f)
        return {};
    const HapticHandle handle{m_NextHandleId++};
    PlayingEffect playing;
    playing.HandleId = handle.Id;
    playing.Effect = std::move(effect);
    playing.Gain = std::isfinite(gain) ? std::max(gain, 0.0f) : 0.0f;
    m_ActiveEffects.push_back(std::move(playing));
    return handle;
}

bool DualChannelHapticPlayer::Stop(HapticHandle handle)
{
    if (!handle.IsValid())
        return false;
    const std::size_t removed = std::erase_if(
        m_ActiveEffects, [handle](const PlayingEffect& entry) { return entry.HandleId == handle.Id; });
    return removed > 0u;
}

void DualChannelHapticPlayer::StopAll()
{
    m_ActiveEffects.clear();
}

void DualChannelHapticPlayer::SetMasterGain(float gain) noexcept
{
    m_MasterGain = std::isfinite(gain) ? std::max(gain, 0.0f) : 0.0f;
}

HapticSample DualChannelHapticPlayer::SampleCurrent() const noexcept
{
    HapticSample mixed;
    for (const PlayingEffect& entry : m_ActiveEffects)
    {
        const HapticSample s = entry.Effect.Sample(entry.ElapsedSeconds);
        const float scale = entry.Gain * m_MasterGain;
        mixed.LowFrequency = SafeClamp01(mixed.LowFrequency + s.LowFrequency * scale);
        mixed.HighFrequency = SafeClamp01(mixed.HighFrequency + s.HighFrequency * scale);
        AdaptiveTriggerParams left = s.LeftTrigger;
        left.Strength = SafeClamp01(left.Strength * scale);
        AdaptiveTriggerParams right = s.RightTrigger;
        right.Strength = SafeClamp01(right.Strength * scale);
        BlendTrigger(mixed.LeftTrigger, left);
        BlendTrigger(mixed.RightTrigger, right);
    }
    return mixed;
}

HapticSample DualChannelHapticPlayer::Advance(float deltaTime)
{
    const float dt = std::isfinite(deltaTime) && deltaTime > 0.0f ? deltaTime : 0.0f;
    for (PlayingEffect& entry : m_ActiveEffects)
        entry.ElapsedSeconds += dt;

    // Sample before reaping so an effect finishing on this frame still delivers its final tail sample if applicable.
    const HapticSample mixed = SampleCurrent();
    std::erase_if(m_ActiveEffects, [](const PlayingEffect& entry) {
        return !entry.Effect.Looping && entry.ElapsedSeconds >= entry.Effect.DurationSeconds;
    });
    return mixed;
}

HapticSample DualChannelHapticPlayer::Update(float deltaTime, InputSystem& input, IHapticOutputSink* hardwareSink)
{
    const HapticSample sample = Advance(deltaTime);
    const HapticHardwareCapabilities caps = hardwareSink != nullptr ? hardwareSink->GetCapabilities()
                                                                    : HapticHardwareCapabilities{};

    const bool anyRumble = sample.LowFrequency > 0.0f || sample.HighFrequency > 0.0f;
    const bool anyTrigger = sample.LeftTrigger.IsActive() || sample.RightTrigger.IsActive();
    const bool wasSinkActive = m_SinkActive;
    bool nextSinkActive = false;

    if (hardwareSink != nullptr && caps.SupportsDualChannelRumble)
    {
        if (m_FallbackRumbleActive)
        {
            input.StopGamepadRumble();
            m_FallbackRumbleActive = false;
        }
        if (anyRumble || wasSinkActive)
        {
            hardwareSink->ApplyDualChannelRumble(sample.LowFrequency, sample.HighFrequency);
            nextSinkActive = nextSinkActive || anyRumble;
        }
    }
    else
    {
        const float combined = sample.CombinedIntensity();
        if (combined > 0.0f)
        {
            input.SetGamepadRumble(combined);
            m_FallbackRumbleActive = true;
        }
        else if (m_FallbackRumbleActive)
        {
            input.StopGamepadRumble();
            m_FallbackRumbleActive = false;
        }
    }

    if (hardwareSink != nullptr && caps.SupportsAdaptiveTriggers)
    {
        if (anyTrigger || wasSinkActive)
        {
            hardwareSink->ApplyAdaptiveTriggers(sample.LeftTrigger, sample.RightTrigger);
            nextSinkActive = nextSinkActive || anyTrigger;
        }
    }

    m_SinkActive = nextSinkActive;
    return sample;
}

} // namespace GameEngine::Input
