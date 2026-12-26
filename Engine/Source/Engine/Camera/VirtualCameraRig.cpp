#include "Engine/Camera/VirtualCameraRig.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/quaternion.hpp>

namespace GameEngine::Camera
{

namespace
{

constexpr float kMinClipSpan = 1e-3f;
constexpr float kMinPositiveScalar = 1e-4f;
constexpr float kParallelDotThreshold = 0.999f;

CameraPose SanitizePose(const CameraPose& pose)
{
    CameraPose result = pose;
    const glm::quat raw = pose.Rotation.GetGLM();
    const float lenSq = raw.x * raw.x + raw.y * raw.y + raw.z * raw.z + raw.w * raw.w;
    if (lenSq > 1e-12f && std::isfinite(lenSq))
    {
        result.Rotation = pose.Rotation.Normalized();
    }
    else
    {
        result.Rotation = Mathematics::Quaternion::Identity();
    }
    result.NearClip = std::max(result.NearClip, kMinPositiveScalar);
    result.FarClip = std::max(result.FarClip, result.NearClip + kMinClipSpan);
    result.FieldOfViewYRadians = std::clamp(result.FieldOfViewYRadians, 0.01f, 3.0f);
    result.OrthographicHalfHeight = std::max(result.OrthographicHalfHeight, kMinPositiveScalar);
    return result;
}

bool WinsOver(const VirtualCamera& candidate, const VirtualCamera& currentBest)
{
    if (candidate.Priority != currentBest.Priority)
        return candidate.Priority > currentBest.Priority;
    return candidate.ActivationOrder > currentBest.ActivationOrder;
}

} // namespace

float EvaluateBlendCurve(CameraBlendCurve curve, float normalizedTime, float exponentialSharpness)
{
    const float t = Math::Clamp01(normalizedTime);
    switch (curve)
    {
    case CameraBlendCurve::Cut:
        return t > 0.0f ? 1.0f : 0.0f;
    case CameraBlendCurve::Linear:
        return t;
    case CameraBlendCurve::SmoothStep:
        return Math::SmoothStep(0.0f, 1.0f, t);
    case CameraBlendCurve::EaseInCubic:
        return t * t * t;
    case CameraBlendCurve::EaseOutCubic:
    {
        const float inv = 1.0f - t;
        return 1.0f - inv * inv * inv;
    }
    case CameraBlendCurve::EaseInOutCubic:
    {
        if (t < 0.5f)
            return 4.0f * t * t * t;
        const float inv = -2.0f * t + 2.0f;
        return 1.0f - (inv * inv * inv) * 0.5f;
    }
    case CameraBlendCurve::Exponential:
    {
        if (exponentialSharpness <= 1e-4f || !std::isfinite(exponentialSharpness))
            return t;
        const float denominator = 1.0f - std::exp(-exponentialSharpness);
        if (denominator <= 1e-6f)
            return t;
        return Math::Clamp01((1.0f - std::exp(-exponentialSharpness * t)) / denominator);
    }
    }
    return t;
}

CameraPose BlendCameraPoses(const CameraPose& fromPose, const CameraPose& toPose, float weight)
{
    const float t = Math::Clamp01(weight);
    if (t <= 0.0f)
        return SanitizePose(fromPose);
    if (t >= 1.0f)
        return SanitizePose(toPose);

    const CameraPose safeFrom = SanitizePose(fromPose);
    const CameraPose safeTo = SanitizePose(toPose);

    glm::quat qFrom = safeFrom.Rotation.GetGLM();
    glm::quat qTo = safeTo.Rotation.GetGLM();
    if (glm::dot(qFrom, qTo) < 0.0f)
        qTo = -qTo;

    CameraPose blended{};
    blended.Position = Mathematics::Vector3{
        Math::Lerp(safeFrom.Position.x, safeTo.Position.x, t),
        Math::Lerp(safeFrom.Position.y, safeTo.Position.y, t),
        Math::Lerp(safeFrom.Position.z, safeTo.Position.z, t)};
    blended.Rotation = Mathematics::Quaternion(glm::normalize(glm::slerp(qFrom, qTo, t)));
    blended.FieldOfViewYRadians = Math::Lerp(safeFrom.FieldOfViewYRadians, safeTo.FieldOfViewYRadians, t);
    blended.NearClip = Math::Lerp(safeFrom.NearClip, safeTo.NearClip, t);
    blended.FarClip = std::max(blended.NearClip + kMinClipSpan,
                               Math::Lerp(safeFrom.FarClip, safeTo.FarClip, t));
    blended.OrthographicHalfHeight = Math::Lerp(safeFrom.OrthographicHalfHeight, safeTo.OrthographicHalfHeight, t);
    blended.IsOrthographic = (t >= 0.5f) ? safeTo.IsOrthographic : safeFrom.IsOrthographic;
    return blended;
}

Mathematics::Quaternion BuildCameraRotation(const Mathematics::Vector3& forward,
                                            const Mathematics::Vector3& upHint)
{
    const Mathematics::Vector3 safeForward =
        forward.NormalizeOr(Mathematics::Vector3{0.0f, 0.0f, 1.0f});
    Mathematics::Vector3 safeUpHint =
        upHint.NormalizeOr(Mathematics::Vector3{0.0f, 1.0f, 0.0f});

    if (std::abs(Mathematics::Vector3::Dot(safeForward, safeUpHint)) > kParallelDotThreshold)
    {
        safeUpHint = (std::abs(safeForward.z) < kParallelDotThreshold)
                         ? Mathematics::Vector3{0.0f, 0.0f, -1.0f}
                         : Mathematics::Vector3{1.0f, 0.0f, 0.0f};
    }

    const Mathematics::Vector3 right =
        Mathematics::Vector3::Cross(safeUpHint, safeForward).NormalizeOr(Mathematics::Vector3{1.0f, 0.0f, 0.0f});
    const Mathematics::Vector3 up =
        Mathematics::Vector3::Cross(safeForward, right).NormalizeOr(Mathematics::Vector3{0.0f, 1.0f, 0.0f});

    const glm::mat3 basis(
        glm::vec3(right.x, right.y, right.z),
        glm::vec3(up.x, up.y, up.z),
        glm::vec3(safeForward.x, safeForward.y, safeForward.z));
    return Mathematics::Quaternion(glm::normalize(glm::quat_cast(basis)));
}

Mathematics::Matrix4x4 BuildViewMatrix(const CameraPose& pose)
{
    const CameraPose safePose = SanitizePose(pose);
    const Mathematics::Vector3 forward =
        safePose.Rotation.Rotate(Mathematics::Vector3{0.0f, 0.0f, 1.0f});
    const Mathematics::Vector3 up =
        safePose.Rotation.Rotate(Mathematics::Vector3{0.0f, 1.0f, 0.0f});
    return Mathematics::Matrix4x4::LookAt(safePose.Position, safePose.Position + forward, up);
}

Mathematics::Matrix4x4 BuildProjectionMatrix(const CameraPose& pose, float aspectRatio)
{
    const CameraPose safePose = SanitizePose(pose);
    const float safeAspect = std::max(aspectRatio, kMinPositiveScalar);
    if (!safePose.IsOrthographic)
    {
        return Mathematics::Matrix4x4::PerspectiveReverseZ(
            safePose.FieldOfViewYRadians, safeAspect, safePose.NearClip, safePose.FarClip);
    }

    const float halfHeight = safePose.OrthographicHalfHeight;
    const float halfWidth = halfHeight * safeAspect;
    const float invRange = 1.0f / (safePose.FarClip - safePose.NearClip);

    glm::mat4 ortho(0.0f);
    ortho[0][0] = 1.0f / halfWidth;
    ortho[1][1] = 1.0f / halfHeight;
    ortho[2][2] = -invRange;
    ortho[3][2] = safePose.FarClip * invRange;
    ortho[3][3] = 1.0f;
    return Mathematics::Matrix4x4(ortho);
}

VirtualCameraRig::VirtualCameraRig(size_t initialCameraCapacity, size_t initialRuleCapacity)
{
    Reserve(initialCameraCapacity, initialRuleCapacity);
}

void VirtualCameraRig::Reserve(size_t cameraCapacity, size_t ruleCapacity)
{
    m_Cameras.reserve(cameraCapacity);
    m_TransitionRules.reserve(ruleCapacity);
}

bool VirtualCameraRig::RegisterOrUpdateCamera(const VirtualCamera& camera)
{
    if (camera.Id == kInvalidVirtualCameraId)
        return false;

    VirtualCamera sanitized = camera;
    sanitized.Pose = SanitizePose(camera.Pose);
    sanitized.Weight = Math::Clamp01(camera.Weight);
    sanitized.BlendIn.DurationSeconds = std::max(camera.BlendIn.DurationSeconds, 0.0f);

    for (VirtualCamera& entry : m_Cameras)
    {
        if (entry.Id != camera.Id)
            continue;

        const bool becameActive = (!entry.Enabled && sanitized.Enabled) ||
                                  (sanitized.Priority > entry.Priority);
        const uint64_t previousOrder = entry.ActivationOrder;
        entry = sanitized;
        entry.ActivationOrder = becameActive ? m_NextActivationOrder++ : previousOrder;
        return true;
    }

    if (sanitized.ActivationOrder == 0u)
        sanitized.ActivationOrder = m_NextActivationOrder++;
    m_Cameras.push_back(sanitized);
    return true;
}

bool VirtualCameraRig::RemoveCamera(VirtualCameraId id)
{
    const auto it = std::find_if(m_Cameras.begin(), m_Cameras.end(),
                                 [id](const VirtualCamera& entry) { return entry.Id == id; });
    if (it == m_Cameras.end())
        return false;

    m_Cameras.erase(it);
    if (m_ActiveOverrideId == id)
        m_ActiveOverrideId = kInvalidVirtualCameraId;
    if (m_PreviousCameraId == id)
        m_PreviousCameraId = kInvalidVirtualCameraId;
    if (m_ActiveCameraId == id)
        m_ActiveCameraId = kInvalidVirtualCameraId;
    return true;
}

void VirtualCameraRig::Clear()
{
    m_Cameras.clear();
    m_TransitionRules.clear();
    m_ActiveOverrideId = kInvalidVirtualCameraId;
    m_ActiveCameraId = kInvalidVirtualCameraId;
    m_PreviousCameraId = kInvalidVirtualCameraId;
    m_BlendStartPose = CameraPose{};
    m_CurrentPose = CameraPose{};
    m_ActiveBlend = CameraBlendSettings{};
    m_BlendElapsedSeconds = 0.0f;
    m_BlendProgress = 1.0f;
    m_IsBlending = false;
    m_HasInitializedPose = false;
}

bool VirtualCameraRig::SetCameraPriority(VirtualCameraId id, int32_t priority)
{
    for (VirtualCamera& entry : m_Cameras)
    {
        if (entry.Id != id)
            continue;
        if (priority != entry.Priority)
        {
            entry.Priority = priority;
            entry.ActivationOrder = m_NextActivationOrder++;
        }
        return true;
    }
    return false;
}

bool VirtualCameraRig::SetCameraEnabled(VirtualCameraId id, bool enabled)
{
    for (VirtualCamera& entry : m_Cameras)
    {
        if (entry.Id != id)
            continue;
        if (!entry.Enabled && enabled)
            entry.ActivationOrder = m_NextActivationOrder++;
        entry.Enabled = enabled;
        return true;
    }
    return false;
}

bool VirtualCameraRig::SetCameraPose(VirtualCameraId id, const CameraPose& pose)
{
    for (VirtualCamera& entry : m_Cameras)
    {
        if (entry.Id != id)
            continue;
        entry.Pose = SanitizePose(pose);
        return true;
    }
    return false;
}

bool VirtualCameraRig::SetCameraBlendIn(VirtualCameraId id, const CameraBlendSettings& blendIn)
{
    for (VirtualCamera& entry : m_Cameras)
    {
        if (entry.Id != id)
            continue;
        entry.BlendIn = blendIn;
        entry.BlendIn.DurationSeconds = std::max(entry.BlendIn.DurationSeconds, 0.0f);
        return true;
    }
    return false;
}

bool VirtualCameraRig::SetCameraWeight(VirtualCameraId id, float weight)
{
    for (VirtualCamera& entry : m_Cameras)
    {
        if (entry.Id != id)
            continue;
        entry.Weight = Math::Clamp01(weight);
        return true;
    }
    return false;
}

void VirtualCameraRig::SetActiveOverride(VirtualCameraId id)
{
    m_ActiveOverrideId = id;
}

void VirtualCameraRig::ClearActiveOverride()
{
    m_ActiveOverrideId = kInvalidVirtualCameraId;
}

void VirtualCameraRig::SetTransitionRule(const VirtualCameraTransitionRule& rule)
{
    for (VirtualCameraTransitionRule& existing : m_TransitionRules)
    {
        if (existing.FromId == rule.FromId && existing.ToId == rule.ToId)
        {
            existing.Blend = rule.Blend;
            existing.Blend.DurationSeconds = std::max(existing.Blend.DurationSeconds, 0.0f);
            return;
        }
    }
    VirtualCameraTransitionRule sanitized = rule;
    sanitized.Blend.DurationSeconds = std::max(sanitized.Blend.DurationSeconds, 0.0f);
    m_TransitionRules.push_back(sanitized);
}

void VirtualCameraRig::ClearTransitionRules()
{
    m_TransitionRules.clear();
}

const VirtualCamera* VirtualCameraRig::FindCamera(VirtualCameraId id) const
{
    if (id == kInvalidVirtualCameraId)
        return nullptr;
    for (const VirtualCamera& entry : m_Cameras)
    {
        if (entry.Id == id)
            return &entry;
    }
    return nullptr;
}

const VirtualCamera* VirtualCameraRig::SelectWinningCamera() const
{
    if (m_ActiveOverrideId != kInvalidVirtualCameraId)
    {
        const VirtualCamera* overrideCam = FindCamera(m_ActiveOverrideId);
        if (overrideCam != nullptr && overrideCam->Enabled)
            return overrideCam;
    }

    const VirtualCamera* best = nullptr;
    for (const VirtualCamera& entry : m_Cameras)
    {
        if (!entry.Enabled || entry.Weight <= 0.0f)
            continue;
        if (best == nullptr || WinsOver(entry, *best))
            best = &entry;
    }
    return best;
}

CameraBlendSettings VirtualCameraRig::ResolveTransitionSettings(VirtualCameraId fromId,
                                                                const VirtualCamera& toCamera) const
{
    // Exact (fromId, toId) rule wins over wildcard rules, which win over the target camera's BlendIn.
    const VirtualCameraTransitionRule* wildcardFrom = nullptr;
    const VirtualCameraTransitionRule* wildcardTo = nullptr;

    for (const VirtualCameraTransitionRule& rule : m_TransitionRules)
    {
        if (rule.FromId == fromId && rule.ToId == toCamera.Id)
            return rule.Blend;
        if (rule.FromId == kInvalidVirtualCameraId && rule.ToId == toCamera.Id)
            wildcardFrom = &rule;
        else if (rule.FromId == fromId && rule.ToId == kInvalidVirtualCameraId)
            wildcardTo = &rule;
    }

    if (wildcardFrom != nullptr)
        return wildcardFrom->Blend;
    if (wildcardTo != nullptr)
        return wildcardTo->Blend;
    return toCamera.BlendIn;
}

const CameraPose& VirtualCameraRig::Update(float deltaSeconds)
{
    const float safeDt = (std::isfinite(deltaSeconds) && deltaSeconds > 0.0f) ? deltaSeconds : 0.0f;
    const VirtualCamera* winner = SelectWinningCamera();
    if (winner == nullptr)
    {
        m_IsBlending = false;
        m_BlendProgress = 1.0f;
        return m_CurrentPose;
    }

    if (!m_HasInitializedPose)
    {
        m_ActiveCameraId = winner->Id;
        m_PreviousCameraId = kInvalidVirtualCameraId;
        m_CurrentPose = winner->Pose;
        m_BlendStartPose = winner->Pose;
        m_BlendElapsedSeconds = 0.0f;
        m_BlendProgress = 1.0f;
        m_IsBlending = false;
        m_HasInitializedPose = true;
        return m_CurrentPose;
    }

    if (winner->Id != m_ActiveCameraId)
    {
        const VirtualCameraId previousId = m_ActiveCameraId;
        m_PreviousCameraId = previousId;
        m_ActiveCameraId = winner->Id;
        m_ActiveBlend = ResolveTransitionSettings(previousId, *winner);
        m_BlendStartPose = m_CurrentPose;
        m_BlendElapsedSeconds = 0.0f;

        if (m_ActiveBlend.Curve == CameraBlendCurve::Cut || m_ActiveBlend.DurationSeconds <= 0.0f)
        {
            m_CurrentPose = winner->Pose;
            m_BlendProgress = 1.0f;
            m_IsBlending = false;
            return m_CurrentPose;
        }

        m_IsBlending = true;
        m_BlendProgress = 0.0f;
    }

    if (m_IsBlending)
    {
        m_BlendElapsedSeconds += safeDt;
        const float duration = std::max(m_ActiveBlend.DurationSeconds, kMinPositiveScalar);
        const float rawT = Math::Clamp01(m_BlendElapsedSeconds / duration);
        const float curvedWeight = EvaluateBlendCurve(
            m_ActiveBlend.Curve, rawT, m_ActiveBlend.ExponentialSharpness);
        const float finalWeight = curvedWeight * Math::Clamp01(winner->Weight);

        m_CurrentPose = BlendCameraPoses(m_BlendStartPose, winner->Pose, finalWeight);
        m_BlendProgress = rawT;

        if (rawT >= 1.0f)
        {
            m_IsBlending = false;
            m_BlendProgress = 1.0f;
            m_CurrentPose = BlendCameraPoses(m_BlendStartPose, winner->Pose, winner->Weight);
        }
        return m_CurrentPose;
    }

    // Track live pose updates on the active camera while honoring its weight against the last blend start pose.
    m_CurrentPose = (winner->Weight >= 1.0f)
                        ? winner->Pose
                        : BlendCameraPoses(m_BlendStartPose, winner->Pose, winner->Weight);
    return m_CurrentPose;
}

void VirtualCameraRig::SnapToActive()
{
    const VirtualCamera* winner = SelectWinningCamera();
    if (winner == nullptr)
        return;

    m_ActiveCameraId = winner->Id;
    m_PreviousCameraId = kInvalidVirtualCameraId;
    m_BlendStartPose = winner->Pose;
    m_CurrentPose = winner->Pose;
    m_BlendElapsedSeconds = 0.0f;
    m_BlendProgress = 1.0f;
    m_IsBlending = false;
    m_HasInitializedPose = true;
}

} // namespace GameEngine::Camera
