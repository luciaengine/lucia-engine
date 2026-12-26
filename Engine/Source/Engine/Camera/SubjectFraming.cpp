#include "Engine/Camera/SubjectFraming.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace GameEngine::Camera
{

namespace
{

constexpr float kMinEpsilon = 1e-4f;
constexpr float kVerificationTolerance = 1e-4f;

struct CameraBasis
{
    Mathematics::Vector3 Right{1.0f, 0.0f, 0.0f};
    Mathematics::Vector3 Up{0.0f, 1.0f, 0.0f};
    Mathematics::Vector3 Forward{0.0f, 0.0f, 1.0f};
    Mathematics::Quaternion Rotation = Mathematics::Quaternion::Identity();
};

CameraBasis BuildBasis(const Mathematics::Vector3& viewDirection, const Mathematics::Vector3& upHint)
{
    CameraBasis basis{};
    basis.Forward = viewDirection.NormalizeOr(Mathematics::Vector3{0.0f, 0.0f, 1.0f});
    basis.Rotation = BuildCameraRotation(basis.Forward, upHint);
    basis.Right = basis.Rotation.Rotate(Mathematics::Vector3{1.0f, 0.0f, 0.0f});
    basis.Up = basis.Rotation.Rotate(Mathematics::Vector3{0.0f, 1.0f, 0.0f});
    return basis;
}

Mathematics::AABB InflateSampleByRatio(const Mathematics::AABB& box, float paddingRatio)
{
    Mathematics::AABB inflated = box;
    if (paddingRatio <= 0.0f || box.IsEmpty())
        return inflated;
    const Mathematics::Vector3 extent = box.max - box.min;
    const Mathematics::Vector3 halfPad = extent * (0.5f * paddingRatio);
    inflated.Inflate(halfPad);
    return inflated;
}

bool HasValidSafeWindow(const SubjectFramingSafeWindow& window)
{
    return std::isfinite(window.MinX) && std::isfinite(window.MaxX) &&
           std::isfinite(window.MinY) && std::isfinite(window.MaxY) &&
           (window.MaxX - window.MinX) > kMinEpsilon &&
           (window.MaxY - window.MinY) > kMinEpsilon;
}

} // namespace

SubjectFramingVerification VerifySubjectFraming(std::span<const Mathematics::AABB> samples,
                                                const SubjectFramingResult& framing,
                                                const SubjectFramingConfig& config)
{
    SubjectFramingVerification verification{};
    if (!framing.Success || !HasValidSafeWindow(config.SafeWindow))
        return verification;

    const Mathematics::Matrix4x4 viewProj = framing.ProjectionMatrix * framing.ViewMatrix;
    const float nearClip = framing.Pose.NearClip;
    const float farClip = framing.Pose.FarClip;

    verification.MinObservedNdcX = std::numeric_limits<float>::max();
    verification.MaxObservedNdcX = std::numeric_limits<float>::lowest();
    verification.MinObservedNdcY = std::numeric_limits<float>::max();
    verification.MaxObservedNdcY = std::numeric_limits<float>::lowest();
    verification.MinObservedViewZ = std::numeric_limits<float>::max();
    verification.MaxObservedViewZ = std::numeric_limits<float>::lowest();
    verification.WorstClearanceMargin = std::numeric_limits<float>::max();

    bool anySample = false;
    for (size_t sampleIndex = 0u; sampleIndex < samples.size(); ++sampleIndex)
    {
        const Mathematics::AABB& box = samples[sampleIndex];
        if (box.IsEmpty())
            continue;
        anySample = true;
        ++verification.SampleCount;

        bool sampleFailed = false;
        const auto corners = box.Corners();
        for (const Mathematics::Vector3& corner : corners)
        {
            const Mathematics::Vector3 viewPos = framing.ViewMatrix.TransformPoint(corner);
            verification.MinObservedViewZ = std::min(verification.MinObservedViewZ, viewPos.z);
            verification.MaxObservedViewZ = std::max(verification.MaxObservedViewZ, viewPos.z);

            if (!std::isfinite(viewPos.z) || viewPos.z < nearClip - kVerificationTolerance ||
                viewPos.z > farClip + kVerificationTolerance)
            {
                sampleFailed = true;
            }

            const Mathematics::Vector4 clip =
                viewProj.Transform(Mathematics::Vector4{corner.x, corner.y, corner.z, 1.0f});
            if (!std::isfinite(clip.w) || clip.w <= 1e-6f)
            {
                sampleFailed = true;
                verification.WorstClearanceMargin = -std::numeric_limits<float>::infinity();
                continue;
            }

            const float ndcX = clip.x / clip.w;
            const float ndcY = clip.y / clip.w;
            verification.MinObservedNdcX = std::min(verification.MinObservedNdcX, ndcX);
            verification.MaxObservedNdcX = std::max(verification.MaxObservedNdcX, ndcX);
            verification.MinObservedNdcY = std::min(verification.MinObservedNdcY, ndcY);
            verification.MaxObservedNdcY = std::max(verification.MaxObservedNdcY, ndcY);

            const float leftClearance = ndcX - config.SafeWindow.MinX;
            const float rightClearance = config.SafeWindow.MaxX - ndcX;
            const float bottomClearance = ndcY - config.SafeWindow.MinY;
            const float topClearance = config.SafeWindow.MaxY - ndcY;
            const float cornerClearance =
                std::min(std::min(leftClearance, rightClearance), std::min(bottomClearance, topClearance));
            verification.WorstClearanceMargin = std::min(verification.WorstClearanceMargin, cornerClearance);

            if (cornerClearance < -kVerificationTolerance)
                sampleFailed = true;
        }

        if (sampleFailed)
        {
            if (verification.FailingSampleCount == 0u)
                verification.FirstFailingSampleIndex = sampleIndex;
            ++verification.FailingSampleCount;
        }
    }

    if (!anySample)
    {
        verification.MinObservedNdcX = 0.0f;
        verification.MaxObservedNdcX = 0.0f;
        verification.MinObservedNdcY = 0.0f;
        verification.MaxObservedNdcY = 0.0f;
        verification.MinObservedViewZ = 0.0f;
        verification.MaxObservedViewZ = 0.0f;
        verification.WorstClearanceMargin = 0.0f;
        verification.AllSamplesInsideSafeWindow = false;
        return verification;
    }

    verification.AllSamplesInsideSafeWindow = (verification.FailingSampleCount == 0u);
    return verification;
}

SubjectFramingResult SolveSubjectFraming(std::span<const Mathematics::AABB> samples,
                                         const SubjectFramingConfig& config)
{
    SubjectFramingResult result{};
    if (samples.empty() || !HasValidSafeWindow(config.SafeWindow))
        return result;

    const float safeAspect = std::max(config.AspectRatio, kMinEpsilon);
    const float safeFovY = std::clamp(config.FieldOfViewYRadians, 0.01f, 3.0f);
    const float safePadding = std::max(config.PaddingRatio, 0.0f);
    const float safeMinNear = std::max(config.MinNearClip, kMinEpsilon);
    const float safeNearMargin = std::max(config.NearMargin, 0.0f);
    const float safeFarMargin = std::max(config.FarMargin, 0.0f);
    const float safeMinDistance = std::max(config.MinDistance, safeMinNear);

    const CameraBasis basis = BuildBasis(config.ViewDirection, config.UpHint);

    float minCamX = std::numeric_limits<float>::max();
    float maxCamX = std::numeric_limits<float>::lowest();
    float minCamY = std::numeric_limits<float>::max();
    float maxCamY = std::numeric_limits<float>::lowest();
    float minCamZ = std::numeric_limits<float>::max();
    float maxCamZ = std::numeric_limits<float>::lowest();

    const float tanHalfY = std::tan(safeFovY * 0.5f);
    const float tanHalfX = tanHalfY * safeAspect;
    const float slopeLeft = config.SafeWindow.MinX * tanHalfX;
    const float slopeRight = config.SafeWindow.MaxX * tanHalfX;
    const float slopeBottom = config.SafeWindow.MinY * tanHalfY;
    const float slopeTop = config.SafeWindow.MaxY * tanHalfY;

    // Linear half-space bounds for perspective camera eye coordinates:
    //   eyeX <= aL + slopeLeft * eyeZ   and   eyeX >= aR + slopeRight * eyeZ
    //   eyeY <= aB + slopeBottom * eyeZ and   eyeY >= aT + slopeTop * eyeZ
    float boundLeft = std::numeric_limits<float>::max();
    float boundRight = std::numeric_limits<float>::lowest();
    float boundBottom = std::numeric_limits<float>::max();
    float boundTop = std::numeric_limits<float>::lowest();

    bool foundNonEmptySample = false;
    for (const Mathematics::AABB& rawSample : samples)
    {
        if (rawSample.IsEmpty())
            continue;
        foundNonEmptySample = true;

        const Mathematics::AABB box = InflateSampleByRatio(rawSample, safePadding);
        const auto corners = box.Corners();
        for (const Mathematics::Vector3& corner : corners)
        {
            const float cx = Mathematics::Vector3::Dot(corner, basis.Right);
            const float cy = Mathematics::Vector3::Dot(corner, basis.Up);
            const float cz = Mathematics::Vector3::Dot(corner, basis.Forward);

            minCamX = std::min(minCamX, cx);
            maxCamX = std::max(maxCamX, cx);
            minCamY = std::min(minCamY, cy);
            maxCamY = std::max(maxCamY, cy);
            minCamZ = std::min(minCamZ, cz);
            maxCamZ = std::max(maxCamZ, cz);

            boundLeft = std::min(boundLeft, cx - slopeLeft * cz);
            boundRight = std::max(boundRight, cx - slopeRight * cz);
            boundBottom = std::min(boundBottom, cy - slopeBottom * cz);
            boundTop = std::max(boundTop, cy - slopeTop * cz);
        }
    }

    if (!foundNonEmptySample)
        return result;

    const float targetZ = 0.5f * (minCamZ + maxCamZ);
    float eyeX = 0.0f;
    float eyeY = 0.0f;
    float eyeZ = 0.0f;
    float nearClip = safeMinNear;
    float farClip = safeMinNear + 1.0f;

    if (config.Projection == SubjectFramingProjection::Orthographic)
    {
        const float safeWidth = config.SafeWindow.MaxX - config.SafeWindow.MinX;
        const float safeHeight = config.SafeWindow.MaxY - config.SafeWindow.MinY;
        const float spanX = std::max(maxCamX - minCamX, kMinEpsilon);
        const float spanY = std::max(maxCamY - minCamY, kMinEpsilon);

        const float requiredFullWidth = (spanX * 2.0f) / safeWidth;
        const float requiredFullHeight = (spanY * 2.0f) / safeHeight;
        const float orthoHalfHeight = 0.5f * std::max(requiredFullHeight, requiredFullWidth / safeAspect);
        const float orthoHalfWidth = orthoHalfHeight * safeAspect;

        const float safeCenterX = 0.5f * (config.SafeWindow.MinX + config.SafeWindow.MaxX);
        const float safeCenterY = 0.5f * (config.SafeWindow.MinY + config.SafeWindow.MaxY);

        eyeX = 0.5f * (minCamX + maxCamX) - safeCenterX * orthoHalfWidth;
        eyeY = 0.5f * (minCamY + maxCamY) - safeCenterY * orthoHalfHeight;

        const float halfDepth = 0.5f * (maxCamZ - minCamZ);
        nearClip = safeMinNear;
        const float distance = std::max(safeMinDistance, halfDepth + nearClip + safeNearMargin);
        eyeZ = targetZ - distance;
        farClip = std::max((maxCamZ - eyeZ) + safeFarMargin, nearClip + 1.0f);

        result.CameraDistance = distance;
        result.OrthographicHalfWidth = orthoHalfWidth;
        result.OrthographicHalfHeight = orthoHalfHeight;
        result.Pose.IsOrthographic = true;
        result.Pose.OrthographicHalfHeight = orthoHalfHeight;
    }
    else
    {
        const float eyeZForX = (boundLeft - boundRight) / (slopeRight - slopeLeft);
        const float eyeZForY = (boundBottom - boundTop) / (slopeTop - slopeBottom);
        const float eyeZForNear = minCamZ - (safeMinNear + safeNearMargin);
        const float eyeZForMinDist = targetZ - safeMinDistance;

        eyeZ = std::min(std::min(eyeZForX, eyeZForY), std::min(eyeZForNear, eyeZForMinDist));

        const float minEyeX = boundRight + slopeRight * eyeZ;
        const float maxEyeX = boundLeft + slopeLeft * eyeZ;
        const float minEyeY = boundTop + slopeTop * eyeZ;
        const float maxEyeY = boundBottom + slopeBottom * eyeZ;

        eyeX = 0.5f * (minEyeX + maxEyeX);
        eyeY = 0.5f * (minEyeY + maxEyeY);

        nearClip = std::max(safeMinNear, (minCamZ - eyeZ) - safeNearMargin);
        farClip = std::max((maxCamZ - eyeZ) + safeFarMargin, nearClip + 1.0f);

        result.CameraDistance = targetZ - eyeZ;
        result.OrthographicHalfWidth = 0.0f;
        result.OrthographicHalfHeight = 0.0f;
        result.Pose.IsOrthographic = false;
        result.Pose.FieldOfViewYRadians = safeFovY;
    }

    const Mathematics::Vector3 eyeWorld =
        basis.Right * eyeX + basis.Up * eyeY + basis.Forward * eyeZ;
    const Mathematics::Vector3 focusWorld =
        basis.Right * eyeX + basis.Up * eyeY + basis.Forward * targetZ;

    result.FocusCenter = focusWorld;
    result.Pose.Position = eyeWorld;
    result.Pose.Rotation = basis.Rotation;
    result.Pose.NearClip = nearClip;
    result.Pose.FarClip = farClip;

    result.ViewMatrix = BuildViewMatrix(result.Pose);
    result.ProjectionMatrix = BuildProjectionMatrix(result.Pose, safeAspect);
    result.Success = true;
    result.Verification = VerifySubjectFraming(samples, result, config);
    return result;
}

} // namespace GameEngine::Camera
