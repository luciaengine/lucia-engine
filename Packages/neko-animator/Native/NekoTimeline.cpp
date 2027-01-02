#include "NekoTimeline.h"

#include "Animation/HumanBone.h"
#include "Mathematics/Angle.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace GameEngine::NekoAnimator
{
namespace
{

using Animation::HumanBone;
using Mathematics::Quaternion;
using Mathematics::Vector3;

Quaternion EulerX(float deg)
{
    return Quaternion::FromAxisAngle(Vector3(1.0f, 0.0f, 0.0f), Mathematics::ToRadians(deg));
}

Quaternion EulerY(float deg)
{
    return Quaternion::FromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), Mathematics::ToRadians(deg));
}

Quaternion EulerZ(float deg)
{
    return Quaternion::FromAxisAngle(Vector3(0.0f, 0.0f, 1.0f), Mathematics::ToRadians(deg));
}

Vector3 CubicHermiteVec3(const Vector3& p0, const Vector3& m0,
                         const Vector3& p1, const Vector3& m1,
                         float t)
{
    const float t2 = t * t;
    const float t3 = t2 * t;
    const float h00 = 2.0f * t3 - 3.0f * t2 + 1.0f;
    const float h10 = t3 - 2.0f * t2 + t;
    const float h01 = -2.0f * t3 + 3.0f * t2;
    const float h11 = t3 - t2;
    return p0 * h00 + m0 * h10 + p1 * h01 + m1 * h11;
}

float SmoothCurveFactor(float t)
{
    return Math::SmoothStep(0.0f, 1.0f, t);
}

} // namespace

void NekoTimeline::Clear()
{
    m_Keyframes.clear();
    m_CurrentTime = 0.0f;
}

void NekoTimeline::SeedDefaultLoopKeyframes()
{
    Clear();
    auto makePose = [](float hipY, float spinePitch, float headYaw, float lArmZ, float rArmZ, float rElbow) {
        Animation::CanonicalHumanoidPose p;
        p.Reset();
        p.SetRootTranslation(Vector3(0.0f, hipY, 0.0f));
        p.SetRotation(HumanBone::Hips, Quaternion::Identity());
        p.SetRotation(HumanBone::Spine, EulerX(spinePitch));
        p.SetRotation(HumanBone::Chest, EulerX(spinePitch * 0.6f));
        p.SetRotation(HumanBone::Head, EulerY(headYaw));
        p.SetRotation(HumanBone::LeftUpperArm, EulerZ(lArmZ));
        p.SetRotation(HumanBone::RightUpperArm, EulerZ(rArmZ));
        p.SetRotation(HumanBone::LeftLowerArm, EulerX(-14.0f));
        p.SetRotation(HumanBone::RightLowerArm, EulerZ(rElbow));
        p.SetRotation(HumanBone::LeftUpperLeg, EulerX(-6.0f));
        p.SetRotation(HumanBone::RightUpperLeg, EulerX(6.0f));
        p.SetRotation(HumanBone::LeftLowerLeg, EulerX(12.0f));
        p.SetRotation(HumanBone::RightLowerLeg, EulerX(8.0f));
        p.Sanitize();
        return p;
    };

    AddKeyframe(0.0f, makePose(0.96f, 2.0f, 0.0f, 70.0f, -70.0f, -10.0f));
    AddKeyframe(0.8f, makePose(0.93f, 6.0f, -14.0f, 62.0f, -110.0f, -45.0f));
    AddKeyframe(1.6f, makePose(0.97f, 1.0f, 14.0f, 66.0f, -124.0f, -20.0f));
    AddKeyframe(2.4f, makePose(0.96f, 2.0f, 0.0f, 70.0f, -70.0f, -10.0f));
    m_Looping = true;
    m_Playing = true;
    m_CurrentTime = 0.0f;
}

void NekoTimeline::SortKeyframes()
{
    std::stable_sort(m_Keyframes.begin(), m_Keyframes.end(),
                     [](const NekoKeyframe& a, const NekoKeyframe& b)
                     {
                         return a.TimeSeconds < b.TimeSeconds;
                     });
}

std::size_t NekoTimeline::AddKeyframe(float timeSeconds, const Animation::CanonicalHumanoidPose& pose)
{
    const float safeTime = (std::isfinite(timeSeconds) && timeSeconds >= 0.0f) ? timeSeconds : 0.0f;
    NekoKeyframe kf;
    kf.TimeSeconds = safeTime;
    kf.Pose = pose;
    kf.Pose.Sanitize();

    // Overwrite nearby existing key within 1e-4s to keep keys clean.
    for (std::size_t i = 0; i < m_Keyframes.size(); ++i)
    {
        if (std::abs(m_Keyframes[i].TimeSeconds - safeTime) <= 1e-4f)
        {
            m_Keyframes[i] = std::move(kf);
            return i;
        }
    }

    m_Keyframes.push_back(std::move(kf));
    SortKeyframes();
    for (std::size_t i = 0; i < m_Keyframes.size(); ++i)
    {
        if (std::abs(m_Keyframes[i].TimeSeconds - safeTime) <= 1e-4f)
            return i;
    }
    return m_Keyframes.size() - 1u;
}

bool NekoTimeline::MoveKeyframe(std::size_t index, float newTimeSeconds)
{
    if (index >= m_Keyframes.size() || !std::isfinite(newTimeSeconds))
        return false;
    m_Keyframes[index].TimeSeconds = std::max(0.0f, newTimeSeconds);
    SortKeyframes();
    return true;
}

bool NekoTimeline::RemoveKeyframe(std::size_t index)
{
    if (index >= m_Keyframes.size())
        return false;
    m_Keyframes.erase(m_Keyframes.begin() + static_cast<std::ptrdiff_t>(index));
    const float dur = GetDurationSeconds();
    if (m_CurrentTime > dur)
        m_CurrentTime = dur;
    return true;
}

bool NekoTimeline::RemoveKeyframeNearest(float timeSeconds, float maxDistanceSeconds)
{
    if (m_Keyframes.empty() || !std::isfinite(timeSeconds))
        return false;
    std::size_t bestIdx = 0u;
    float bestDist = std::numeric_limits<float>::infinity();
    for (std::size_t i = 0; i < m_Keyframes.size(); ++i)
    {
        const float d = std::abs(m_Keyframes[i].TimeSeconds - timeSeconds);
        if (d < bestDist)
        {
            bestDist = d;
            bestIdx = i;
        }
    }
    if (bestDist > maxDistanceSeconds)
        return false;
    return RemoveKeyframe(bestIdx);
}

float NekoTimeline::GetDurationSeconds() const
{
    if (m_Keyframes.empty())
        return 0.0f;
    return std::max(0.0f, m_Keyframes.back().TimeSeconds);
}

void NekoTimeline::SetFrameRate(float fps)
{
    if (!std::isfinite(fps))
        return;
    m_FrameRate = std::clamp(fps, 1.0f, 120.0f);
}

float NekoTimeline::WrapOrClampTime(float timeSeconds) const
{
    const float duration = GetDurationSeconds();
    if (!std::isfinite(timeSeconds) || duration <= 1e-6f)
        return 0.0f;
    if (!m_Looping)
        return std::clamp(timeSeconds, 0.0f, duration);
    float t = std::fmod(timeSeconds, duration);
    if (t < 0.0f)
        t += duration;
    return t;
}

void NekoTimeline::SetCurrentTime(float timeSeconds)
{
    m_CurrentTime = WrapOrClampTime(timeSeconds);
}

void NekoTimeline::StepFrames(int deltaFrames)
{
    const float step = static_cast<float>(deltaFrames) / m_FrameRate;
    m_CurrentTime = WrapOrClampTime(m_CurrentTime + step);
}

void NekoTimeline::Advance(float deltaSeconds, float speedScale)
{
    if (!m_Playing || !std::isfinite(deltaSeconds) || deltaSeconds <= 0.0f)
        return;
    const float speed = std::isfinite(speedScale) ? std::max(0.0f, speedScale) : 1.0f;
    m_CurrentTime = WrapOrClampTime(m_CurrentTime + deltaSeconds * speed);
}

bool NekoTimeline::Evaluate(float timeSeconds, Animation::CanonicalHumanoidPose& outPose) const
{
    if (m_Keyframes.empty())
    {
        outPose.Reset();
        return false;
    }
    if (m_Keyframes.size() == 1u)
    {
        outPose = m_Keyframes.front().Pose;
        outPose.Sanitize();
        return true;
    }

    const float tSample = WrapOrClampTime(timeSeconds);
    if (tSample <= m_Keyframes.front().TimeSeconds)
    {
        outPose = m_Keyframes.front().Pose;
        outPose.Sanitize();
        return true;
    }
    if (tSample >= m_Keyframes.back().TimeSeconds)
    {
        outPose = m_Keyframes.back().Pose;
        outPose.Sanitize();
        return true;
    }

    std::size_t idx1 = 1u;
    while (idx1 < m_Keyframes.size() && m_Keyframes[idx1].TimeSeconds < tSample)
        ++idx1;
    const std::size_t idx0 = idx1 - 1u;

    const NekoKeyframe& k0 = m_Keyframes[idx0];
    const NekoKeyframe& k1 = m_Keyframes[idx1];
    const float span = std::max(1e-6f, k1.TimeSeconds - k0.TimeSeconds);
    const float u = std::clamp((tSample - k0.TimeSeconds) / span, 0.0f, 1.0f);
    const float easedU = (k0.AutoTangent && k1.AutoTangent) ? SmoothCurveFactor(u) : u;

    Animation::CanonicalHumanoidPose::Blend(k0.Pose, k1.Pose, easedU, outPose);

    // Upgrade root translation to Catmull-Rom / cubic Hermite across neighboring keys.
    if (k0.Pose.HasRootTranslation || k1.Pose.HasRootTranslation)
    {
        const Vector3 p0 = k0.Pose.RootTranslation;
        const Vector3 p1 = k1.Pose.RootTranslation;
        const Vector3 pPrev = (idx0 > 0u) ? m_Keyframes[idx0 - 1u].Pose.RootTranslation : p0;
        const Vector3 pNext = (idx1 + 1u < m_Keyframes.size()) ? m_Keyframes[idx1 + 1u].Pose.RootTranslation : p1;
        const Vector3 m0 = (p1 - pPrev) * 0.5f;
        const Vector3 m1 = (pNext - p0) * 0.5f;
        outPose.SetRootTranslation(CubicHermiteVec3(p0, m0, p1, m1, u));
    }

    outPose.Sanitize();
    return true;
}

bool NekoTimeline::EvaluateCurrent(Animation::CanonicalHumanoidPose& outPose) const
{
    return Evaluate(m_CurrentTime, outPose);
}

} // namespace GameEngine::NekoAnimator
