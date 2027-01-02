#pragma once

#include "Animation/Humanoid/CanonicalHumanoidPose.h"
#include "Types/Types.h"

#include <string>
#include <vector>

namespace GameEngine::AjianMotion
{

/// Single timestamped canonical pose sample inside a motion clip.
struct AjianMotionFrame
{
    float TimeSeconds = 0.0f;
    Animation::CanonicalHumanoidPose Pose;
};

/// In-memory motion clip carrying canonical humanoid poses sorted by time.
struct AjianMotionClip
{
    std::string Name;
    bool Looping = true;
    std::vector<AjianMotionFrame> Frames;

    float GetDurationSeconds() const;
    void SortFrames();
};

/// Source interface implemented by clip players or future external motion backends.
class IAjianMotionSource
{
  public:
    virtual ~IAjianMotionSource() = default;
    virtual float GetDurationSeconds() const = 0;
    virtual bool Sample(float timeSeconds, Animation::CanonicalHumanoidPose& outPose) const = 0;
};

/// Deterministic keyframe interpolator over an AjianMotionClip.
class AjianClipMotionSource final : public IAjianMotionSource
{
  public:
    explicit AjianClipMotionSource(AjianMotionClip clip);

    float GetDurationSeconds() const override { return m_Clip.GetDurationSeconds(); }
    bool Sample(float timeSeconds, Animation::CanonicalHumanoidPose& outPose) const override;

    const AjianMotionClip& GetClip() const { return m_Clip; }

  private:
    AjianMotionClip m_Clip;
};

} // namespace GameEngine::AjianMotion
