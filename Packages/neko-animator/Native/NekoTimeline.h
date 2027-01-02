#pragma once

#include "Animation/HumanBone.h"
#include "Animation/Humanoid/CanonicalHumanoidPose.h"
#include "NekoAnimatorComponent.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::NekoAnimator
{

/// Evaluates an easing mode over normalized segment fraction `u` in [0, 1].
float EvaluateEasing(Components::NekoEasingMode mode, float u);

/// Single keyframe inside a multi-keyframe humanoid pose timeline.
struct NekoKeyframe
{
    float TimeSeconds = 0.0f;
    Animation::CanonicalHumanoidPose Pose;
    bool AutoTangent = true;
    Components::NekoEasingMode Easing = Components::NekoEasingMode::EaseInOut;
};

class NekoTimeline;

/// Parameters for clip range action tools operating on [RangeStartFrame, RangeEndFrame].
struct NekoActionParams
{
    Components::NekoActionTool Tool = Components::NekoActionTool::SpinOrFlip;
    Components::NekoBodyPart BodyPart = Components::NekoBodyPart::WholeBody;
    int RangeStartFrame = 0;
    int RangeEndFrame = 72;
    float Amount = 1.0f;
    int SpinAxis = 1; // 0 = front/backflip (X), 1 = turn (Y), 2 = sideflip (Z)
    Animation::HumanBone TrackBone = Animation::HumanBone::RightHand;
    const NekoTimeline* SourceClip = nullptr;
};

/// Result metadata returned by NekoTimeline::ApplyActionTool.
struct NekoActionResult
{
    bool Success = false;
    int ResultFrame = -1;
    float PeakSpeedMetersPerSec = 0.0f;
    std::string Message;
};

/// Multi-keyframe pose timeline with easing curves, action tools, and BVH/JSON serialization.
class NekoTimeline
{
  public:
    void Clear();
    void SeedDefaultLoopKeyframes();

    std::size_t AddKeyframe(float timeSeconds,
                            const Animation::CanonicalHumanoidPose& pose,
                            Components::NekoEasingMode easing = Components::NekoEasingMode::EaseInOut);
    bool MoveKeyframe(std::size_t index, float newTimeSeconds);
    bool RemoveKeyframe(std::size_t index);
    bool RemoveKeyframeNearest(float timeSeconds, float maxDistanceSeconds = 0.25f);

    const std::vector<NekoKeyframe>& GetKeyframes() const { return m_Keyframes; }
    std::size_t GetKeyframeCount() const { return m_Keyframes.size(); }
    std::vector<int> GetKeyframeFrames() const;
    float GetDurationSeconds() const;

    void SetLooping(bool looping) { m_Looping = looping; }
    bool IsLooping() const { return m_Looping; }

    void SetPlaying(bool playing) { m_Playing = playing; }
    bool IsPlaying() const { return m_Playing; }

    void SetFrameRate(float fps);
    float GetFrameRate() const { return m_FrameRate; }

    void SetClipLengthFrames(int totalFrames);
    int GetClipLengthFrames() const;

    void SetCurrentTime(float timeSeconds);
    float GetCurrentTime() const { return m_CurrentTime; }
    int GetCurrentFrame() const;
    void SetCurrentFrame(int frame);

    void StepFrames(int deltaFrames);
    void JumpFirstFrame();
    void JumpLastFrame();
    void JumpPrevKey();
    void JumpNextKey();
    void Advance(float deltaSeconds, float speedScale = 1.0f);

    bool SetKeyframeEasing(std::size_t index, Components::NekoEasingMode easing);
    void SetAllKeyframesEasing(Components::NekoEasingMode easing);
    bool SetCurrentKeyframeEasing(Components::NekoEasingMode easing);

    bool Evaluate(float timeSeconds, Animation::CanonicalHumanoidPose& outPose) const;
    bool EvaluateCurrent(Animation::CanonicalHumanoidPose& outPose) const;

    /// Runs one of the 10 upstream clip-range action tools in place.
    NekoActionResult ApplyActionTool(const NekoActionParams& params);

    /// Exports the sampled clip as standards-compliant ASCII BVH.
    bool ExportToBvh(std::string& outBvh) const;

    /// Exports keyframes and metadata as JSON.
    bool ExportToJson(std::string& outJson) const;

    /// Imports keyframes and metadata from JSON produced by ExportToJson.
    bool ImportFromJson(std::string_view jsonText, std::string* outError = nullptr);

    /// Imports a BVH ASCII clip into this timeline.
    bool ImportFromBvh(std::string_view bvhText, std::string* outError = nullptr);

  private:
    float WrapOrClampTime(float timeSeconds) const;
    void SortKeyframes();

    std::vector<NekoKeyframe> m_Keyframes;
    float m_CurrentTime = 0.0f;
    float m_FrameRate = 30.0f;
    int m_ClipLengthFrames = 72;
    bool m_Looping = true;
    bool m_Playing = true;
};

} // namespace GameEngine::NekoAnimator
