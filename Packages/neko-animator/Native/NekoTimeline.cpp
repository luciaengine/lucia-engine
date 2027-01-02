#include "NekoTimeline.h"

#include "Animation/HumanBone.h"
#include "Mathematics/Angle.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "NekoAnimator.h"
#include "Types/StringUtils.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

namespace GameEngine::NekoAnimator
{
namespace
{

using Animation::CanonicalHumanoidPose;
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

/// Computes approximate canonical model-space bone position for velocity tracking.
Vector3 EstimateBoneModelPos(const CanonicalHumanoidPose& pose, HumanBone targetBone)
{
    const auto& table = GetNekoBoneTable();
    std::array<Vector3, kNekoCanonicalBoneCount> pos{};
    std::array<Quaternion, kNekoCanonicalBoneCount> rot{};
    for (std::size_t i = 0; i < table.size(); ++i)
    {
        const auto& meta = table[i];
        const Quaternion localRot = pose.GetRotation(meta.Bone);
        if (meta.ParentIndex < 0)
        {
            pos[i] = pose.HasRootTranslation ? pose.RootTranslation : meta.RestOffset;
            rot[i] = localRot;
        }
        else
        {
            const auto p = static_cast<std::size_t>(meta.ParentIndex);
            pos[i] = pos[p] + rot[p].Rotate(meta.RestOffset);
            rot[i] = (rot[p] * localRot).Normalized();
        }
    }
    const int idx = NekoBoneIndexFromHumanBone(targetBone);
    if (idx < 0)
        return pos[0];
    return pos[static_cast<std::size_t>(idx)];
}

/// Builds a clean fallback donor clip when Borrow/Join runs without an external SourceClip.
NekoTimeline MakeDefaultDonorClip(float fps)
{
    NekoTimeline donor;
    donor.SetFrameRate(fps);
    auto makePose = [](float hipY, float lArmZ, float rArmZ, float rElbow, float headYaw) {
        CanonicalHumanoidPose p;
        p.Reset();
        p.SetRootTranslation(Vector3(0.0f, hipY, 0.0f));
        p.SetRotation(HumanBone::LeftUpperArm, EulerZ(lArmZ));
        p.SetRotation(HumanBone::RightUpperArm, EulerZ(rArmZ));
        p.SetRotation(HumanBone::RightLowerArm, EulerZ(rElbow));
        p.SetRotation(HumanBone::Head, EulerY(headYaw));
        p.Sanitize();
        return p;
    };
    donor.AddKeyframe(0.0f, makePose(0.96f, 65.0f, -125.0f, -25.0f, 12.0f));
    donor.AddKeyframe(0.6f, makePose(0.94f, 60.0f, -135.0f, -55.0f, -12.0f));
    donor.AddKeyframe(1.2f, makePose(0.96f, 65.0f, -125.0f, -25.0f, 12.0f));
    return donor;
}

void WriteBvhJointHierarchy(std::ostringstream& oss, int boneIndex, int indent)
{
    const auto& table = GetNekoBoneTable();
    const auto& meta = table[static_cast<std::size_t>(boneIndex)];
    const std::string pad(static_cast<std::size_t>(indent) * 2u, ' ');
    const std::string inner(static_cast<std::size_t>(indent + 1) * 2u, ' ');

    if (boneIndex == 0)
        oss << "ROOT " << Animation::HumanBoneToString(meta.Bone) << "\n";
    else
        oss << pad << "JOINT " << Animation::HumanBoneToString(meta.Bone) << "\n";
    oss << pad << "{\n";
    oss << inner << "OFFSET " << std::fixed << std::setprecision(4)
        << meta.RestOffset.x << " " << meta.RestOffset.y << " " << meta.RestOffset.z << "\n";
    if (boneIndex == 0)
        oss << inner << "CHANNELS 6 Xposition Yposition Zposition Zrotation Yrotation Xrotation\n";
    else
        oss << inner << "CHANNELS 3 Zrotation Yrotation Xrotation\n";

    bool hasChild = false;
    for (std::size_t c = 0; c < table.size(); ++c)
    {
        if (table[c].ParentIndex == boneIndex)
        {
            hasChild = true;
            WriteBvhJointHierarchy(oss, static_cast<int>(c), indent + 1);
        }
    }
    if (!hasChild)
    {
        oss << inner << "End Site\n"
            << inner << "{\n"
            << inner << "  OFFSET 0.0000 0.0500 0.0000\n"
            << inner << "}\n";
    }
    oss << pad << "}\n";
}

void CollectBvhOrder(int boneIndex, std::vector<int>& outOrder)
{
    outOrder.push_back(boneIndex);
    const auto& table = GetNekoBoneTable();
    for (std::size_t c = 0; c < table.size(); ++c)
    {
        if (table[c].ParentIndex == boneIndex)
            CollectBvhOrder(static_cast<int>(c), outOrder);
    }
}

Vector3 QuatToBvhZyxDegrees(const Quaternion& q)
{
    return NekoQuatToEulerDegrees(q);
}

Quaternion ComposeBvhRotChannel(const std::vector<std::string>& channelNames,
                                  const std::vector<float>& values,
                                  std::size_t startIdx)
{
    Quaternion q = Quaternion::Identity();
    for (std::size_t i = 0; i < channelNames.size() && (startIdx + i) < values.size(); ++i)
    {
        const std::string& ch = channelNames[i];
        const float v = values[startIdx + i];
        if (EqualsIgnoreCase(ch, "Xrotation"))
            q = (q * EulerX(v)).Normalized();
        else if (EqualsIgnoreCase(ch, "Yrotation"))
            q = (q * EulerY(v)).Normalized();
        else if (EqualsIgnoreCase(ch, "Zrotation"))
            q = (q * EulerZ(v)).Normalized();
    }
    return q;
}

} // namespace

float EvaluateEasing(Components::NekoEasingMode mode, float u)
{
    const float t = Math::Clamp01(std::isfinite(u) ? u : 0.0f);
    switch (mode)
    {
    case Components::NekoEasingMode::Linear:
        return t;
    case Components::NekoEasingMode::EaseIn:
        return t * t * t;
    case Components::NekoEasingMode::EaseOut:
    {
        const float inv = 1.0f - t;
        return 1.0f - inv * inv * inv;
    }
    case Components::NekoEasingMode::EaseInOut:
        return Math::SmoothStep(0.0f, 1.0f, t);
    case Components::NekoEasingMode::Step:
        return (t < 1.0f) ? 0.0f : 1.0f;
    }
    return t;
}

void NekoTimeline::Clear()
{
    m_Keyframes.clear();
    m_CurrentTime = 0.0f;
}

void NekoTimeline::SeedDefaultLoopKeyframes()
{
    Clear();
    auto makePose = [](float hipY, float spinePitch, float headYaw, float lArmZ, float rArmZ, float rElbow) {
        CanonicalHumanoidPose p;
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
    m_ClipLengthFrames = static_cast<int>(std::lround(2.4f * m_FrameRate));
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

std::size_t NekoTimeline::AddKeyframe(float timeSeconds,
                                      const CanonicalHumanoidPose& pose,
                                      Components::NekoEasingMode easing)
{
    const float safeTime = (std::isfinite(timeSeconds) && timeSeconds >= 0.0f) ? timeSeconds : 0.0f;
    NekoKeyframe kf;
    kf.TimeSeconds = safeTime;
    kf.Pose = pose;
    kf.Pose.Sanitize();
    kf.Easing = easing;
    kf.AutoTangent = (easing == Components::NekoEasingMode::EaseInOut);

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
    const int lastFrame = static_cast<int>(std::lround(m_Keyframes.back().TimeSeconds * m_FrameRate));
    if (lastFrame > m_ClipLengthFrames)
        m_ClipLengthFrames = lastFrame;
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

std::vector<int> NekoTimeline::GetKeyframeFrames() const
{
    std::vector<int> frames;
    frames.reserve(m_Keyframes.size());
    for (const auto& kf : m_Keyframes)
        frames.push_back(static_cast<int>(std::lround(kf.TimeSeconds * m_FrameRate)));
    return frames;
}

float NekoTimeline::GetDurationSeconds() const
{
    const float keyDur = m_Keyframes.empty() ? 0.0f : std::max(0.0f, m_Keyframes.back().TimeSeconds);
    if (m_Keyframes.empty())
        return 0.0f;
    return keyDur;
}

void NekoTimeline::SetFrameRate(float fps)
{
    if (!std::isfinite(fps))
        return;
    m_FrameRate = std::clamp(fps, 1.0f, 120.0f);
}

void NekoTimeline::SetClipLengthFrames(int totalFrames)
{
    const int clamped = std::clamp(totalFrames, 1, 3600);
    const float oldDur = GetDurationSeconds();
    const float newDur = static_cast<float>(clamped) / m_FrameRate;
    m_ClipLengthFrames = clamped;

    if (!m_Keyframes.empty() && oldDur > 1e-5f && std::abs(newDur - oldDur) > 1e-4f)
    {
        if (newDur < oldDur)
        {
            CanonicalHumanoidPose endPose;
            Evaluate(newDur, endPose);
            std::erase_if(m_Keyframes, [newDur](const NekoKeyframe& kf) { return kf.TimeSeconds > newDur + 1e-4f; });
            AddKeyframe(newDur, endPose);
        }
        else
        {
            const CanonicalHumanoidPose tail = m_Keyframes.back().Pose;
            AddKeyframe(newDur, tail);
        }
    }
    m_CurrentTime = WrapOrClampTime(m_CurrentTime);
}

int NekoTimeline::GetClipLengthFrames() const
{
    const float dur = GetDurationSeconds();
    if (dur > 1e-5f)
        return std::max(1, static_cast<int>(std::lround(dur * m_FrameRate)));
    return std::max(1, m_ClipLengthFrames);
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

int NekoTimeline::GetCurrentFrame() const
{
    return std::max(0, static_cast<int>(std::lround(m_CurrentTime * m_FrameRate)));
}

void NekoTimeline::SetCurrentFrame(int frame)
{
    const int maxFrame = GetClipLengthFrames();
    const int clamped = std::clamp(frame, 0, maxFrame);
    m_CurrentTime = std::clamp(static_cast<float>(clamped) / m_FrameRate, 0.0f, GetDurationSeconds());
}

void NekoTimeline::StepFrames(int deltaFrames)
{
    const float step = static_cast<float>(deltaFrames) / m_FrameRate;
    m_CurrentTime = WrapOrClampTime(m_CurrentTime + step);
}

void NekoTimeline::JumpFirstFrame()
{
    m_CurrentTime = 0.0f;
}

void NekoTimeline::JumpLastFrame()
{
    m_CurrentTime = GetDurationSeconds();
}

void NekoTimeline::JumpPrevKey()
{
    if (m_Keyframes.empty())
        return;
    constexpr float kEps = 1e-3f;
    for (std::size_t i = m_Keyframes.size(); i > 0u; --i)
    {
        if (m_Keyframes[i - 1u].TimeSeconds < m_CurrentTime - kEps)
        {
            m_CurrentTime = m_Keyframes[i - 1u].TimeSeconds;
            return;
        }
    }
    m_CurrentTime = m_Keyframes.front().TimeSeconds;
}

void NekoTimeline::JumpNextKey()
{
    if (m_Keyframes.empty())
        return;
    constexpr float kEps = 1e-3f;
    for (const auto& kf : m_Keyframes)
    {
        if (kf.TimeSeconds > m_CurrentTime + kEps)
        {
            m_CurrentTime = kf.TimeSeconds;
            return;
        }
    }
    m_CurrentTime = m_Keyframes.back().TimeSeconds;
}

void NekoTimeline::Advance(float deltaSeconds, float speedScale)
{
    if (!m_Playing || !std::isfinite(deltaSeconds) || deltaSeconds <= 0.0f)
        return;
    const float speed = std::isfinite(speedScale) ? std::max(0.0f, speedScale) : 1.0f;
    m_CurrentTime = WrapOrClampTime(m_CurrentTime + deltaSeconds * speed);
}

bool NekoTimeline::SetKeyframeEasing(std::size_t index, Components::NekoEasingMode easing)
{
    if (index >= m_Keyframes.size())
        return false;
    m_Keyframes[index].Easing = easing;
    m_Keyframes[index].AutoTangent = (easing == Components::NekoEasingMode::EaseInOut);
    return true;
}

void NekoTimeline::SetAllKeyframesEasing(Components::NekoEasingMode easing)
{
    for (auto& kf : m_Keyframes)
    {
        kf.Easing = easing;
        kf.AutoTangent = (easing == Components::NekoEasingMode::EaseInOut);
    }
}

bool NekoTimeline::SetCurrentKeyframeEasing(Components::NekoEasingMode easing)
{
    if (m_Keyframes.empty())
        return false;
    std::size_t bestIdx = 0u;
    float bestDist = std::numeric_limits<float>::infinity();
    for (std::size_t i = 0; i < m_Keyframes.size(); ++i)
    {
        const float d = std::abs(m_Keyframes[i].TimeSeconds - m_CurrentTime);
        if (d < bestDist)
        {
            bestDist = d;
            bestIdx = i;
        }
    }
    return SetKeyframeEasing(bestIdx, easing);
}

bool NekoTimeline::Evaluate(float timeSeconds, CanonicalHumanoidPose& outPose) const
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

    const float clipStart = m_Keyframes.front().TimeSeconds;
    const float clipEnd = m_Keyframes.back().TimeSeconds;
    const float tSample = (std::isfinite(timeSeconds) && timeSeconds >= clipStart && timeSeconds <= clipEnd)
                              ? timeSeconds
                              : WrapOrClampTime(timeSeconds);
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

    Components::NekoEasingMode effectiveEase = k0.Easing;
    if (effectiveEase == Components::NekoEasingMode::EaseInOut && (!k0.AutoTangent || !k1.AutoTangent))
        effectiveEase = Components::NekoEasingMode::Linear;
    const float easedU = EvaluateEasing(effectiveEase, u);

    CanonicalHumanoidPose::Blend(k0.Pose, k1.Pose, easedU, outPose);

    if (effectiveEase != Components::NekoEasingMode::Step &&
        (k0.Pose.HasRootTranslation || k1.Pose.HasRootTranslation))
    {
        if (effectiveEase == Components::NekoEasingMode::EaseInOut)
        {
            const Vector3 p0 = k0.Pose.RootTranslation;
            const Vector3 p1 = k1.Pose.RootTranslation;
            const Vector3 pPrev = (idx0 > 0u) ? m_Keyframes[idx0 - 1u].Pose.RootTranslation : p0;
            const Vector3 pNext = (idx1 + 1u < m_Keyframes.size()) ? m_Keyframes[idx1 + 1u].Pose.RootTranslation : p1;
            const Vector3 m0 = (p1 - pPrev) * 0.5f;
            const Vector3 m1 = (pNext - p0) * 0.5f;
            outPose.SetRootTranslation(CubicHermiteVec3(p0, m0, p1, m1, u));
        }
        else
        {
            const Vector3 p0 = k0.Pose.RootTranslation;
            const Vector3 p1 = k1.Pose.RootTranslation;
            outPose.SetRootTranslation(Vector3(
                Math::Lerp(p0.x, p1.x, easedU),
                Math::Lerp(p0.y, p1.y, easedU),
                Math::Lerp(p0.z, p1.z, easedU)));
        }
    }

    outPose.Sanitize();
    return true;
}

bool NekoTimeline::EvaluateCurrent(CanonicalHumanoidPose& outPose) const
{
    return Evaluate(m_CurrentTime, outPose);
}

NekoActionResult NekoTimeline::ApplyActionTool(const NekoActionParams& params)
{
    NekoActionResult res;
    if (m_Keyframes.empty())
    {
        res.Message = "Timeline has no keyframes.";
        return res;
    }

    const int totalFrames = GetClipLengthFrames();
    const int fStart = std::clamp(std::min(params.RangeStartFrame, params.RangeEndFrame), 0, totalFrames);
    const int fEnd = std::clamp(std::max(params.RangeStartFrame, params.RangeEndFrame), fStart, totalFrames);
    const float tStart = static_cast<float>(fStart) / m_FrameRate;
    const float tEnd = static_cast<float>(fEnd) / m_FrameRate;
    const float spanSec = tEnd - tStart;

    switch (params.Tool)
    {
    case Components::NekoActionTool::SpinOrFlip:
    {
        const float turns = (std::isfinite(params.Amount) && std::abs(params.Amount) > 1e-4f) ? params.Amount : 1.0f;
        const int spanFrames = std::max(1, fEnd - fStart);
        const int steps = std::clamp(std::max(8, static_cast<int>(std::ceil(std::abs(turns) * 8.0f))), 4, spanFrames);
        Vector3 axis(0.0f, 1.0f, 0.0f);
        if (params.SpinAxis == 0)
            axis = Vector3(1.0f, 0.0f, 0.0f);
        else if (params.SpinAxis == 2)
            axis = Vector3(0.0f, 0.0f, 1.0f);

        std::vector<NekoKeyframe> sampled;
        sampled.reserve(static_cast<std::size_t>(steps + 1));
        for (int s = 0; s <= steps; ++s)
        {
            const float u = static_cast<float>(s) / static_cast<float>(steps);
            const float t = tStart + spanSec * u;
            CanonicalHumanoidPose pose;
            Evaluate(t, pose);
            const float angleRad = Mathematics::ToRadians(360.0f * turns * u);
            const Quaternion spinQ = Quaternion::FromAxisAngle(axis, angleRad);
            pose.SetRotation(HumanBone::Hips, (spinQ * pose.GetRotation(HumanBone::Hips)).Normalized());
            NekoKeyframe kf;
            kf.TimeSeconds = t;
            kf.Pose = pose;
            kf.Easing = Components::NekoEasingMode::Linear;
            kf.AutoTangent = false;
            sampled.push_back(std::move(kf));
        }

        std::erase_if(m_Keyframes, [tStart, tEnd](const NekoKeyframe& kf) {
            return kf.TimeSeconds >= tStart - 1e-4f && kf.TimeSeconds <= tEnd + 1e-4f;
        });
        for (const auto& kf : sampled)
            AddKeyframe(kf.TimeSeconds, kf.Pose, kf.Easing);
        res.Success = true;
        res.Message = "Applied spin/flip (" + std::to_string(turns) + " turns) over frames " +
                      std::to_string(fStart) + ".." + std::to_string(fEnd) + ".";
        return res;
    }

    case Components::NekoActionTool::Speed:
    {
        const float factor = std::clamp(std::isfinite(params.Amount) ? params.Amount : 1.0f, 0.1f, 8.0f);
        if (spanSec <= 1e-4f)
        {
            res.Message = "Choose a non-empty frame range for Speed.";
            return res;
        }
        CanonicalHumanoidPose startPose;
        CanonicalHumanoidPose endPose;
        Evaluate(tStart, startPose);
        Evaluate(tEnd, endPose);
        AddKeyframe(tStart, startPose);
        AddKeyframe(tEnd, endPose);

        const float newSpan = spanSec / factor;
        const float delta = newSpan - spanSec;
        for (auto& kf : m_Keyframes)
        {
            if (kf.TimeSeconds > tStart + 1e-4f && kf.TimeSeconds <= tEnd + 1e-4f)
                kf.TimeSeconds = tStart + (kf.TimeSeconds - tStart) / factor;
            else if (kf.TimeSeconds > tEnd + 1e-4f)
                kf.TimeSeconds = std::max(0.0f, kf.TimeSeconds + delta);
        }
        SortKeyframes();
        m_ClipLengthFrames = GetClipLengthFrames();
        m_CurrentTime = WrapOrClampTime(m_CurrentTime);
        res.Success = true;
        res.Message = "Retimed frames " + std::to_string(fStart) + ".." + std::to_string(fEnd) +
                      " by " + std::to_string(factor) + "x.";
        return res;
    }

    case Components::NekoActionTool::PauseOnHit:
    {
        const int holdFrames = std::clamp(
            static_cast<int>(std::lround((std::isfinite(params.Amount) && params.Amount >= 1.0f) ? params.Amount : 4.0f)),
            1, 120);
        const float holdTime = static_cast<float>(holdFrames) / m_FrameRate;
        const float hitTime = m_CurrentTime;
        CanonicalHumanoidPose hitPose;
        Evaluate(hitTime, hitPose);

        for (auto& kf : m_Keyframes)
        {
            if (kf.TimeSeconds > hitTime + 1e-4f)
                kf.TimeSeconds += holdTime;
        }
        AddKeyframe(hitTime, hitPose, Components::NekoEasingMode::Linear);
        AddKeyframe(hitTime + holdTime, hitPose, Components::NekoEasingMode::EaseInOut);
        m_ClipLengthFrames = GetClipLengthFrames();
        res.Success = true;
        res.Message = "Inserted " + std::to_string(holdFrames) + "-frame impact hold at frame " +
                      std::to_string(GetCurrentFrame()) + ".";
        return res;
    }

    case Components::NekoActionTool::CutOut:
    {
        if (spanSec <= 1e-4f)
        {
            res.Message = "Choose a non-empty frame range for Cut out.";
            return res;
        }
        CanonicalHumanoidPose startPose;
        CanonicalHumanoidPose endPose;
        Evaluate(tStart, startPose);
        Evaluate(tEnd, endPose);

        std::vector<NekoKeyframe> kept;
        for (const auto& kf : m_Keyframes)
        {
            if (kf.TimeSeconds > tStart + 1e-4f && kf.TimeSeconds < tEnd - 1e-4f)
            {
                NekoKeyframe shifted = kf;
                shifted.TimeSeconds -= tStart;
                kept.push_back(std::move(shifted));
            }
        }
        m_Keyframes.clear();
        AddKeyframe(0.0f, startPose);
        for (const auto& kf : kept)
            AddKeyframe(kf.TimeSeconds, kf.Pose, kf.Easing);
        AddKeyframe(spanSec, endPose);
        m_ClipLengthFrames = std::max(1, fEnd - fStart);
        m_CurrentTime = 0.0f;
        res.Success = true;
        res.Message = "Trimmed clip to frames " + std::to_string(fStart) + ".." + std::to_string(fEnd) + ".";
        return res;
    }

    case Components::NekoActionTool::Travel:
    {
        const float scale = std::clamp(std::isfinite(params.Amount) ? params.Amount : 0.0f, -4.0f, 8.0f);
        CanonicalHumanoidPose anchorPose;
        Evaluate(tStart, anchorPose);
        const Vector3 origin = anchorPose.HasRootTranslation ? anchorPose.RootTranslation : Vector3(0.0f, 0.96f, 0.0f);

        for (auto& kf : m_Keyframes)
        {
            if (kf.TimeSeconds >= tStart - 1e-4f && kf.TimeSeconds <= tEnd + 1e-4f && kf.Pose.HasRootTranslation)
            {
                const Vector3 p = kf.Pose.RootTranslation;
                kf.Pose.SetRootTranslation(Vector3(
                    origin.x + (p.x - origin.x) * scale,
                    p.y,
                    origin.z + (p.z - origin.z) * scale));
            }
        }
        res.Success = true;
        res.Message = "Scaled horizontal travel by " + std::to_string(scale) + "x.";
        return res;
    }

    case Components::NekoActionTool::FaceAnotherWay:
    {
        const float yawDeg = (std::isfinite(params.Amount) && std::abs(params.Amount) > 1.5f)
                                 ? params.Amount
                                 : (params.Amount * 90.0f);
        const Quaternion turnQ = EulerY(yawDeg);
        const Vector3 origin = m_Keyframes.front().Pose.HasRootTranslation
                                   ? m_Keyframes.front().Pose.RootTranslation
                                   : Vector3(0.0f, 0.96f, 0.0f);
        for (auto& kf : m_Keyframes)
        {
            kf.Pose.SetRotation(HumanBone::Hips, (turnQ * kf.Pose.GetRotation(HumanBone::Hips)).Normalized());
            if (kf.Pose.HasRootTranslation)
            {
                const Vector3 rel = kf.Pose.RootTranslation - origin;
                const Vector3 rotRel = turnQ.Rotate(Vector3(rel.x, 0.0f, rel.z));
                kf.Pose.SetRootTranslation(Vector3(origin.x + rotRel.x, kf.Pose.RootTranslation.y, origin.z + rotRel.z));
            }
        }
        res.Success = true;
        res.Message = "Rotated clip heading by " + std::to_string(yawDeg) + " deg.";
        return res;
    }

    case Components::NekoActionTool::BorrowFromAnother:
    {
        const NekoTimeline fallbackDonor = MakeDefaultDonorClip(m_FrameRate);
        const NekoTimeline& donor = (params.SourceClip && params.SourceClip->GetKeyframeCount() > 0u)
                                        ? *params.SourceClip
                                        : fallbackDonor;
        const std::vector<HumanBone> partBones = GetBodyPartBones(params.BodyPart);
        const int steps = std::clamp(std::max(4, (fEnd - fStart) / 3), 2, 60);

        std::vector<NekoKeyframe> sampled;
        sampled.reserve(static_cast<std::size_t>(steps + 1));
        for (int s = 0; s <= steps; ++s)
        {
            const float u = static_cast<float>(s) / static_cast<float>(steps);
            const float t = tStart + spanSec * u;
            CanonicalHumanoidPose basePose;
            CanonicalHumanoidPose donorPose;
            Evaluate(t, basePose);
            donor.Evaluate(u * donor.GetDurationSeconds(), donorPose);
            for (HumanBone b : partBones)
            {
                const auto slot = static_cast<std::size_t>(b);
                if (donorPose.HasRotation[slot] != 0u)
                    basePose.SetRotation(b, donorPose.GetRotation(b));
            }
            NekoKeyframe kf;
            kf.TimeSeconds = t;
            kf.Pose = basePose;
            kf.Easing = Components::NekoEasingMode::EaseInOut;
            sampled.push_back(std::move(kf));
        }

        std::erase_if(m_Keyframes, [tStart, tEnd](const NekoKeyframe& kf) {
            return kf.TimeSeconds >= tStart - 1e-4f && kf.TimeSeconds <= tEnd + 1e-4f;
        });
        for (const auto& kf : sampled)
            AddKeyframe(kf.TimeSeconds, kf.Pose, kf.Easing);
        res.Success = true;
        res.Message = std::string("Borrowed ") + NekoBodyPartName(params.BodyPart) + " motion over frames " +
                      std::to_string(fStart) + ".." + std::to_string(fEnd) + ".";
        return res;
    }

    case Components::NekoActionTool::JoinAnother:
    {
        const NekoTimeline fallbackDonor = MakeDefaultDonorClip(m_FrameRate);
        const NekoTimeline& donor = (params.SourceClip && params.SourceClip->GetKeyframeCount() > 0u)
                                        ? *params.SourceClip
                                        : fallbackDonor;
        const float baseEnd = GetDurationSeconds();
        const Vector3 tailRoot = m_Keyframes.back().Pose.HasRootTranslation
                                     ? m_Keyframes.back().Pose.RootTranslation
                                     : Vector3(0.0f, 0.96f, 0.0f);
        const Vector3 donorStart = donor.GetKeyframes().front().Pose.HasRootTranslation
                                       ? donor.GetKeyframes().front().Pose.RootTranslation
                                       : Vector3(0.0f, 0.96f, 0.0f);
        const Vector3 offset(tailRoot.x - donorStart.x, 0.0f, tailRoot.z - donorStart.z);
        const float transitionGap = 1.0f / m_FrameRate;

        for (const auto& kf : donor.GetKeyframes())
        {
            CanonicalHumanoidPose shifted = kf.Pose;
            if (shifted.HasRootTranslation)
                shifted.SetRootTranslation(shifted.RootTranslation + offset);
            AddKeyframe(baseEnd + transitionGap + kf.TimeSeconds, shifted, kf.Easing);
        }
        m_ClipLengthFrames = GetClipLengthFrames();
        res.Success = true;
        res.Message = "Joined clip; total length is now " + std::to_string(m_ClipLengthFrames) + " frames.";
        return res;
    }

    case Components::NekoActionTool::HoldStill:
    {
        const std::vector<HumanBone> partBones = GetBodyPartBones(params.BodyPart);
        CanonicalHumanoidPose holdPose;
        Evaluate(tStart, holdPose);
        CanonicalHumanoidPose endPose;
        Evaluate(tEnd, endPose);

        // Ensure endpoints exist and freeze `partBones` across [tStart, tEnd].
        AddKeyframe(tStart, holdPose);
        AddKeyframe(tEnd, endPose);
        for (auto& kf : m_Keyframes)
        {
            if (kf.TimeSeconds >= tStart - 1e-4f && kf.TimeSeconds <= tEnd + 1e-4f)
            {
                for (HumanBone b : partBones)
                {
                    const auto slot = static_cast<std::size_t>(b);
                    if (holdPose.HasRotation[slot] != 0u)
                        kf.Pose.SetRotation(b, holdPose.GetRotation(b));
                }
            }
        }
        res.Success = true;
        res.Message = std::string("Held ") + NekoBodyPartName(params.BodyPart) + " still over frames " +
                      std::to_string(fStart) + ".." + std::to_string(fEnd) + ".";
        return res;
    }

    case Components::NekoActionTool::FindFastestMoment:
    {
        int bestFrame = fStart;
        float bestSpeed = 0.0f;
        const float dtFrame = 1.0f / m_FrameRate;
        CanonicalHumanoidPose prevPose;
        Evaluate(static_cast<float>(fStart) / m_FrameRate, prevPose);
        Vector3 prevPos = EstimateBoneModelPos(prevPose, params.TrackBone);

        for (int f = fStart + 1; f <= fEnd; ++f)
        {
            CanonicalHumanoidPose curPose;
            Evaluate(static_cast<float>(f) / m_FrameRate, curPose);
            const Vector3 curPos = EstimateBoneModelPos(curPose, params.TrackBone);
            const float speed = (curPos - prevPos).Length() / dtFrame;
            if (speed > bestSpeed)
            {
                bestSpeed = speed;
                bestFrame = f;
            }
            prevPos = curPos;
        }
        SetCurrentFrame(bestFrame);
        res.Success = true;
        res.ResultFrame = bestFrame;
        res.PeakSpeedMetersPerSec = bestSpeed;
        res.Message = std::string(Animation::HumanBoneToString(params.TrackBone)) +
                      " peaks at frame " + std::to_string(bestFrame) + " (" +
                      std::to_string(static_cast<int>(std::lround(bestSpeed * 10.0f)) / 10.0f) + " m/s).";
        return res;
    }
    }

    res.Message = "Unknown action tool.";
    return res;
}

bool NekoTimeline::ExportToBvh(std::string& outBvh) const
{
    if (m_Keyframes.empty())
        return false;

    std::ostringstream oss;
    oss << "HIERARCHY\n";
    WriteBvhJointHierarchy(oss, 0, 0);

    std::vector<int> order;
    order.reserve(kNekoCanonicalBoneCount);
    CollectBvhOrder(0, order);

    const int frameCount = std::max(1, GetClipLengthFrames() + 1);
    const float frameTime = 1.0f / m_FrameRate;
    oss << "MOTION\n";
    oss << "Frames: " << frameCount << "\n";
    oss << "Frame Time: " << std::fixed << std::setprecision(6) << frameTime << "\n";

    const auto& table = GetNekoBoneTable();
    for (int f = 0; f < frameCount; ++f)
    {
        CanonicalHumanoidPose pose;
        Evaluate(static_cast<float>(f) * frameTime, pose);
        const Vector3 root = pose.HasRootTranslation ? pose.RootTranslation : Vector3(0.0f, 0.96f, 0.0f);
        oss << std::fixed << std::setprecision(4) << root.x << " " << root.y << " " << root.z;

        for (int boneIdx : order)
        {
            const HumanBone bone = table[static_cast<std::size_t>(boneIdx)].Bone;
            const Vector3 deg = QuatToBvhZyxDegrees(pose.GetRotation(bone));
            oss << " " << deg.z << " " << deg.y << " " << deg.x;
        }
        oss << "\n";
    }

    outBvh = oss.str();
    return true;
}

bool NekoTimeline::ExportToJson(std::string& outJson) const
{
    if (m_Keyframes.empty())
        return false;

    nlohmann::json root;
    root["format"] = "neko-animator-clip";
    root["version"] = 1;
    root["fps"] = m_FrameRate;
    root["clipLengthFrames"] = GetClipLengthFrames();
    root["looping"] = m_Looping;

    nlohmann::json keys = nlohmann::json::array();
    const auto& table = GetNekoBoneTable();
    for (const auto& kf : m_Keyframes)
    {
        nlohmann::json kObj;
        kObj["time"] = kf.TimeSeconds;
        kObj["frame"] = static_cast<int>(std::lround(kf.TimeSeconds * m_FrameRate));
        kObj["easing"] = static_cast<int>(kf.Easing);
        kObj["autoTangent"] = kf.AutoTangent;
        if (kf.Pose.HasRootTranslation)
        {
            kObj["rootTranslation"] = {
                kf.Pose.RootTranslation.x,
                kf.Pose.RootTranslation.y,
                kf.Pose.RootTranslation.z,
            };
        }
        nlohmann::json bonesObj = nlohmann::json::object();
        for (const auto& meta : table)
        {
            const auto slot = static_cast<std::size_t>(meta.Bone);
            if (kf.Pose.HasRotation[slot] != 0u)
            {
                const glm::quat& g = kf.Pose.GetRotation(meta.Bone).GetGLM();
                bonesObj[Animation::HumanBoneToString(meta.Bone)] = {g.w, g.x, g.y, g.z};
            }
        }
        kObj["rotations"] = std::move(bonesObj);
        keys.push_back(std::move(kObj));
    }
    root["keyframes"] = std::move(keys);
    outJson = root.dump(2);
    return true;
}

bool NekoTimeline::ImportFromJson(std::string_view jsonText, std::string* outError)
{
    nlohmann::json root;
    try
    {
        root = nlohmann::json::parse(jsonText.begin(), jsonText.end());
    }
    catch (const std::exception& ex)
    {
        if (outError)
            *outError = std::string("JSON parse error: ") + ex.what();
        return false;
    }

    if (!root.is_object() || !root.contains("keyframes") || !root["keyframes"].is_array() || root["keyframes"].empty())
    {
        if (outError)
            *outError = "Clip JSON is missing a non-empty keyframes array.";
        return false;
    }

    Clear();
    if (root.contains("fps") && root["fps"].is_number())
        SetFrameRate(root["fps"].get<float>());
    if (root.contains("looping") && root["looping"].is_boolean())
        m_Looping = root["looping"].get<bool>();

    for (const auto& kObj : root["keyframes"])
    {
        if (!kObj.is_object())
            continue;
        float time = 0.0f;
        if (kObj.contains("time") && kObj["time"].is_number())
            time = kObj["time"].get<float>();
        else if (kObj.contains("frame") && kObj["frame"].is_number())
            time = kObj["frame"].get<float>() / m_FrameRate;

        auto easing = Components::NekoEasingMode::EaseInOut;
        if (kObj.contains("easing") && kObj["easing"].is_number_integer())
        {
            const int raw = std::clamp(kObj["easing"].get<int>(), 0, 4);
            easing = static_cast<Components::NekoEasingMode>(raw);
        }

        CanonicalHumanoidPose pose;
        pose.Reset();
        if (kObj.contains("rootTranslation") && kObj["rootTranslation"].is_array() && kObj["rootTranslation"].size() == 3u)
        {
            pose.SetRootTranslation(Vector3(
                kObj["rootTranslation"][0].get<float>(),
                kObj["rootTranslation"][1].get<float>(),
                kObj["rootTranslation"][2].get<float>()));
        }
        if (kObj.contains("rotations") && kObj["rotations"].is_object())
        {
            for (auto it = kObj["rotations"].begin(); it != kObj["rotations"].end(); ++it)
            {
                const HumanBone bone = Animation::HumanBoneFromString(it.key());
                if (bone == HumanBone::None || !it.value().is_array() || it.value().size() != 4u)
                    continue;
                pose.SetRotation(bone, Quaternion(
                    it.value()[0].get<float>(),
                    it.value()[1].get<float>(),
                    it.value()[2].get<float>(),
                    it.value()[3].get<float>()).Normalized());
            }
        }
        AddKeyframe(time, pose, easing);
    }

    if (root.contains("clipLengthFrames") && root["clipLengthFrames"].is_number_integer())
        m_ClipLengthFrames = std::max(1, root["clipLengthFrames"].get<int>());
    else
        m_ClipLengthFrames = GetClipLengthFrames();

    m_CurrentTime = 0.0f;
    return !m_Keyframes.empty();
}

bool NekoTimeline::ImportFromBvh(std::string_view bvhText, std::string* outError)
{
    struct JointChannelInfo
    {
        HumanBone Bone = HumanBone::None;
        int ChannelCount = 0;
        std::vector<std::string> ChannelNames;
    };

    std::vector<JointChannelInfo> joints;
    bool inMotion = false;
    bool inEndSite = false;
    float frameTime = 1.0f / 30.0f;
    std::vector<std::vector<float>> motionRows;

    std::istringstream iss{std::string(bvhText)};
    std::string rawLine;
    while (std::getline(iss, rawLine))
    {
        const std::string_view line = TrimWhitespaceView(rawLine);
        if (line.empty())
            continue;

        if (!inMotion)
        {
            if (EqualsIgnoreCase(line, "MOTION"))
            {
                inMotion = true;
                continue;
            }
            if (line.starts_with("End Site"))
            {
                inEndSite = true;
                continue;
            }
            if (line == "}")
            {
                inEndSite = false;
                continue;
            }
            if (line.starts_with("ROOT ") || line.starts_with("JOINT "))
            {
                inEndSite = false;
                const std::size_t sp = line.find(' ');
                const std::string_view boneName = TrimWhitespaceView(line.substr(sp + 1u));
                JointChannelInfo info;
                info.Bone = Animation::HumanBoneFromString(boneName);
                joints.push_back(info);
                continue;
            }
            if (line.starts_with("CHANNELS ") && !inEndSite && !joints.empty())
            {
                std::istringstream chs{std::string(line.substr(9u))};
                int count = 0;
                if (chs >> count)
                {
                    joints.back().ChannelCount = std::max(0, count);
                    joints.back().ChannelNames.clear();
                    std::string chName;
                    for (int ci = 0; ci < count && (chs >> chName); ++ci)
                        joints.back().ChannelNames.push_back(chName);
                }
                continue;
            }
        }
        else
        {
            if (line.starts_with("Frames:"))
                continue;
            if (line.starts_with("Frame Time:"))
            {
                const std::string_view ftView = TrimWhitespaceView(line.substr(11u));
                try
                {
                    const float parsed = std::stof(std::string(ftView));
                    if (std::isfinite(parsed) && parsed > 1e-4f)
                        frameTime = parsed;
                }
                catch (...)
                {
                }
                continue;
            }

            std::vector<float> values;
            std::istringstream rowStream{std::string(line)};
            float val = 0.0f;
            while (rowStream >> val)
                values.push_back(val);
            if (!values.empty())
                motionRows.push_back(std::move(values));
        }
    }

    if (joints.empty() || motionRows.empty())
    {
        if (outError)
            *outError = "BVH input did not contain valid HIERARCHY and MOTION frames.";
        return false;
    }

    Clear();
    SetFrameRate(1.0f / frameTime);

    for (std::size_t r = 0; r < motionRows.size(); ++r)
    {
        const auto& vals = motionRows[r];
        CanonicalHumanoidPose pose;
        pose.Reset();
        std::size_t cursor = 0u;
        for (const auto& j : joints)
        {
            if (cursor + static_cast<std::size_t>(j.ChannelCount) > vals.size())
                break;
            Vector3 rootPos(0.0f, 0.96f, 0.0f);
            bool hasPos = false;
            for (std::size_t ci = 0; ci < j.ChannelNames.size() && (cursor + ci) < vals.size(); ++ci)
            {
                const std::string& ch = j.ChannelNames[ci];
                if (EqualsIgnoreCase(ch, "Xposition")) { rootPos.x = vals[cursor + ci]; hasPos = true; }
                else if (EqualsIgnoreCase(ch, "Yposition")) { rootPos.y = vals[cursor + ci]; hasPos = true; }
                else if (EqualsIgnoreCase(ch, "Zposition")) { rootPos.z = vals[cursor + ci]; hasPos = true; }
            }
            if (hasPos && j.Bone == HumanBone::Hips)
                pose.SetRootTranslation(rootPos);
            if (j.Bone != HumanBone::None && !j.ChannelNames.empty())
                pose.SetRotation(j.Bone, ComposeBvhRotChannel(j.ChannelNames, vals, cursor));
            cursor += static_cast<std::size_t>(j.ChannelCount);
        }
        AddKeyframe(static_cast<float>(r) * frameTime, pose, Components::NekoEasingMode::Linear);
    }

    m_ClipLengthFrames = std::max(1, static_cast<int>(motionRows.size()) - 1);
    m_CurrentTime = 0.0f;
    return !m_Keyframes.empty();
}

} // namespace GameEngine::NekoAnimator
