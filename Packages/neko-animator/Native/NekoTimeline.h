#pragma once

#include "Animation/Humanoid/CanonicalHumanoidPose.h"

#include <cstddef>
#include <vector>

namespace GameEngine::NekoAnimator
{

/// Single keyframe inside a multi-keyframe humanoid pose timeline.
struct NekoKeyframe
{
    float TimeSeconds = 0.0f;
    Animation::CanonicalHumanoidPose Pose;
    bool AutoTangent = true;
};

/// Multi-keyframe pose timeline with Hermite translation + slerp rotation interpolation.
class NekoTimeline
{
  public:
    void Clear();
    void SeedDefaultLoopKeyframes();

    std::size_t AddKeyframe(float timeSeconds, const Animation::CanonicalHumanoidPose& pose);
    bool MoveKeyframe(std::size_t index, float newTimeSeconds);
    bool RemoveKeyframe(std::size_t index);
    bool RemoveKeyframeNearest(float timeSeconds, float maxDistanceSeconds = 0.25f);

    const std::vector<NekoKeyframe>& GetKeyframes() const { return m_Keyframes; }
    std::size_t GetKeyframeCount() const { return m_Keyframes.size(); }
    float GetDurationSeconds() const;

    void SetLooping(bool looping) { m_Looping = looping; }
    bool IsLooping() const { return m_Looping; }

    void SetPlaying(bool playing) { m_Playing = playing; }
    bool IsPlaying() const { return m_Playing; }

    void SetFrameRate(float fps);
    float GetFrameRate() const { return m_FrameRate; }

    void SetCurrentTime(float timeSeconds);
    float GetCurrentTime() const { return m_CurrentTime; }

    void StepFrames(int deltaFrames);
    void Advance(float deltaSeconds, float speedScale = 1.0f);

    bool Evaluate(float timeSeconds, Animation::CanonicalHumanoidPose& outPose) const;
    bool EvaluateCurrent(Animation::CanonicalHumanoidPose& outPose) const;

  private:
    float WrapOrClampTime(float timeSeconds) const;
    void SortKeyframes();

    std::vector<NekoKeyframe> m_Keyframes;
    float m_CurrentTime = 0.0f;
    float m_FrameRate = 30.0f;
    bool m_Looping = true;
    bool m_Playing = true;
};

} // namespace GameEngine::NekoAnimator
