#include "Animation/AnimationPlayer.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace GameEngine
{
namespace Animation
{

bool AnimationPlayer::Play(const std::string& animationName)
{
    AnimationPlayerActive active;
    if (!Resolve(animationName, active))
        return false;
    const float32 blendSeconds = active.DefaultBlendSeconds;
    Start(std::move(active), blendSeconds);
    return true;
}

void AnimationPlayer::PlayAsset(GUID assetGuid, AssetType type, bool loop)
{
    AnimationPlayerActive active;
    active.AssetGuid = assetGuid;
    active.Type = type;
    active.Loop = loop;
    Start(std::move(active), 0.0f);
}

bool AnimationPlayer::PlaySection(const std::string& animationName, float32 startSeconds, float32 endSeconds)
{
    AnimationPlayerActive active;
    if (!Resolve(animationName, active))
        return false;
    active.HasSection = true;
    active.SectionStartSeconds = std::max(0.0f, startSeconds);
    active.SectionEndSeconds = std::max(active.SectionStartSeconds, endSeconds);
    active.TimeSeconds = active.SectionStartSeconds;
    Start(std::move(active), 0.0f);
    return true;
}

bool AnimationPlayer::PlayWithBlend(const std::string& animationName, float32 blendSeconds)
{
    AnimationPlayerActive active;
    if (!Resolve(animationName, active))
        return false;
    Start(std::move(active), std::max(0.0f, blendSeconds));
    return true;
}

bool AnimationPlayer::Queue(const std::string& animationName)
{
    AnimationPlayerActive active;
    if (!Resolve(animationName, active))
        return false;
    m_QueuedName = animationName;
    return true;
}

void AnimationPlayer::Seek(float32 timeSeconds)
{
    if (!std::isfinite(timeSeconds))
    {
        m_MotionHistoryReset = true;
        return;
    }
    const float32 time = std::max(0.0f, timeSeconds);
    m_Current.TimeSeconds = m_Current.HasSection
        ? std::clamp(time, m_Current.SectionStartSeconds, m_Current.SectionEndSeconds)
        : time;
}

void AnimationPlayer::Pause()
{
    m_Paused = true;
}

void AnimationPlayer::Resume()
{
    if (m_Playing)
        m_Paused = false;
}

void AnimationPlayer::Stop()
{
    m_Playing = false;
    m_Paused = false;
    m_MotionHistoryReset = false;
    m_QueuedName.clear();
    m_Current = {};
    m_Previous = {};
    m_BlendElapsedSeconds = 0.0f;
    m_BlendDurationSeconds = 0.0f;
}

bool AnimationPlayer::ConsumeMotionHistoryReset()
{
    const bool reset = m_MotionHistoryReset;
    m_MotionHistoryReset = false;
    return reset;
}

AnimationUpdateReport AnimationPlayer::Update(float32 deltaSeconds, float32 currentDurationSeconds)
{
    AnimationUpdateReport report{};
    if (!m_Playing || m_Paused)
        return report;

    if (!std::isfinite(deltaSeconds) || deltaSeconds < 0.0f)
    {
        report.Status = AnimationUpdateStatus::InvalidTime;
        report.AffectedCount = 1;
        return report;
    }

    if (!std::isfinite(currentDurationSeconds) || currentDurationSeconds < 0.0f)
    {
        report.Status = AnimationUpdateStatus::InvalidDuration;
        report.AffectedCount = 1;
        return report;
    }

    if (!std::isfinite(m_Current.Speed) || !std::isfinite(m_Current.TimeSeconds))
    {
        m_Current.TimeSeconds = m_Current.HasSection && std::isfinite(m_Current.SectionStartSeconds)
            ? std::max(0.0f, m_Current.SectionStartSeconds)
            : 0.0f;
        if (!std::isfinite(m_Current.Speed))
            m_Current.Speed = 1.0f;
        m_MotionHistoryReset = true;
        report.Status = AnimationUpdateStatus::InvalidPose;
        report.AffectedCount = 1;
        report.MotionHistoryReset = true;
        return report;
    }

    const float32 dt = deltaSeconds;
    const float32 nextTime = m_Current.TimeSeconds + dt * m_Current.Speed;
    if (!std::isfinite(nextTime))
    {
        m_MotionHistoryReset = true;
        report.Status = AnimationUpdateStatus::InvalidPose;
        report.AffectedCount = 1;
        report.MotionHistoryReset = true;
        return report;
    }

    m_Current.TimeSeconds = nextTime;
    if (IsBlending())
        m_BlendElapsedSeconds = std::min(m_BlendDurationSeconds, m_BlendElapsedSeconds + dt);

    const float32 start = m_Current.HasSection ? m_Current.SectionStartSeconds : 0.0f;
    const float32 end = m_Current.HasSection ? m_Current.SectionEndSeconds : currentDurationSeconds;
    const float32 duration = std::max(0.0f, end - start);
    if (!m_Current.HasSection && duration <= 0.0f)
        return report;

    if (m_Current.TimeSeconds < end)
        return report;

    if (!m_QueuedName.empty())
    {
        const std::string queued = std::move(m_QueuedName);
        m_QueuedName.clear();
        AnimationPlayerActive next;
        if (Resolve(queued, next))
        {
            m_Current.TimeSeconds = end;
            const float32 blendSeconds = next.DefaultBlendSeconds;
            Start(std::move(next), blendSeconds);
            return report;
        }
    }

    if (m_Current.Loop && duration > 0.0f)
    {
        m_Current.TimeSeconds = start + Math::Wrap(m_Current.TimeSeconds - start, duration);
    }
    else
    {
        m_Current.TimeSeconds = end;
        m_BlendElapsedSeconds = m_BlendDurationSeconds;
        m_Playing = false;
    }
    return report;
}

float32 AnimationPlayer::GetBlendWeight() const
{
    if (m_BlendDurationSeconds <= 0.0f)
        return 1.0f;
    return Math::Clamp01(m_BlendElapsedSeconds / m_BlendDurationSeconds);
}

bool AnimationPlayer::Resolve(const std::string& animationName, AnimationPlayerActive& outActive) const
{
    if (!m_Library)
        return false;
    const AnimationLibraryEntry* entry = m_Library->Find(animationName);
    if (!entry)
        return false;
    outActive.Name = entry->Name;
    outActive.AssetGuid = entry->AssetGuid;
    outActive.Type = entry->Type;
    outActive.DefaultBlendSeconds = entry->DefaultBlendSeconds;
    outActive.Loop = entry->Loop;
    return true;
}

void AnimationPlayer::Start(AnimationPlayerActive active, float32 blendSeconds)
{
    m_Previous = m_Current;
    m_Current = std::move(active);
    m_BlendDurationSeconds = blendSeconds;
    m_BlendElapsedSeconds = 0.0f;
    m_Playing = true;
    m_Paused = false;
}

} // namespace Animation
} // namespace GameEngine
