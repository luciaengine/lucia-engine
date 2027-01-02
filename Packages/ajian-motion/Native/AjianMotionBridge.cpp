#include "AjianMotionBridge.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::AjianMotion
{
namespace
{

float ResolveSampleTime(float timeSeconds, float durationSeconds, bool looping)
{
    if (!std::isfinite(timeSeconds) || durationSeconds <= 0.0f)
        return 0.0f;
    if (!looping)
        return std::clamp(timeSeconds, 0.0f, durationSeconds);

    float wrapped = std::fmod(timeSeconds, durationSeconds);
    if (wrapped < 0.0f)
        wrapped += durationSeconds;
    return wrapped;
}

} // namespace

float AjianMotionClip::GetDurationSeconds() const
{
    if (Frames.empty())
        return 0.0f;
    const float duration = Frames.back().TimeSeconds;
    return (std::isfinite(duration) && duration > 0.0f) ? duration : 0.0f;
}

void AjianMotionClip::SortFrames()
{
    std::stable_sort(Frames.begin(), Frames.end(),
                     [](const AjianMotionFrame& a, const AjianMotionFrame& b)
                     {
                         return a.TimeSeconds < b.TimeSeconds;
                     });
}

AjianClipMotionSource::AjianClipMotionSource(AjianMotionClip clip)
    : m_Clip(std::move(clip))
{
    m_Clip.SortFrames();
    for (AjianMotionFrame& frame : m_Clip.Frames)
        frame.Pose.Sanitize();
}

bool AjianClipMotionSource::Sample(float timeSeconds, Animation::CanonicalHumanoidPose& outPose) const
{
    if (m_Clip.Frames.empty())
    {
        outPose.Reset();
        return false;
    }

    if (m_Clip.Frames.size() == 1u)
    {
        outPose = m_Clip.Frames.front().Pose;
        outPose.Sanitize();
        return true;
    }

    const float duration = m_Clip.GetDurationSeconds();
    const float sampleTime = ResolveSampleTime(timeSeconds, duration, m_Clip.Looping);

    if (sampleTime <= m_Clip.Frames.front().TimeSeconds)
    {
        outPose = m_Clip.Frames.front().Pose;
        outPose.Sanitize();
        return true;
    }
    if (sampleTime >= m_Clip.Frames.back().TimeSeconds)
    {
        outPose = m_Clip.Frames.back().Pose;
        outPose.Sanitize();
        return true;
    }

    const auto upperIt = std::lower_bound(
        m_Clip.Frames.begin(),
        m_Clip.Frames.end(),
        sampleTime,
        [](const AjianMotionFrame& frame, float targetTime)
        {
            return frame.TimeSeconds < targetTime;
        });

    if (upperIt == m_Clip.Frames.begin())
    {
        outPose = upperIt->Pose;
        outPose.Sanitize();
        return true;
    }

    const AjianMotionFrame& next = *upperIt;
    const AjianMotionFrame& prev = *(upperIt - 1);
    const float span = next.TimeSeconds - prev.TimeSeconds;
    const float alpha = (span > 1e-6f) ? std::clamp((sampleTime - prev.TimeSeconds) / span, 0.0f, 1.0f) : 0.0f;
    Animation::CanonicalHumanoidPose::Blend(prev.Pose, next.Pose, alpha, outPose);
    return true;
}

} // namespace GameEngine::AjianMotion
