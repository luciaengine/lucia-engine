#include "NekoAnimator.h"

#include "Animation/HumanBone.h"
#include "Mathematics/Angle.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine::NekoAnimator
{
namespace
{

using Animation::HumanBone;
using Mathematics::Quaternion;
using Mathematics::Vector3;

constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;
constexpr float kMaxHeadYawRadians = 1.22173048f;   // 70 deg
constexpr float kMaxHeadPitchRadians = 0.78539816f; // 45 deg
constexpr float kMaxSpineLeanRadians = 0.52359878f; // 30 deg
constexpr float kMaxSpringAngleRad = 1.04719755f;   // 60 deg

float ClampFinite(float value, float minValue, float maxValue)
{
    if (!std::isfinite(value))
        return 0.0f;
    return std::clamp(value, minValue, maxValue);
}

void ComposeRotation(Animation::CanonicalHumanoidPose& pose,
                     HumanBone bone,
                     const Quaternion& delta)
{
    const Quaternion current = pose.GetRotation(bone);
    pose.SetRotation(bone, (current * delta).Normalized());
}

Quaternion MirrorQuaternionX(const Quaternion& q)
{
    const glm::quat& g = q.GetGLM();
    return Quaternion(g.w, g.x, -g.y, -g.z).Normalized();
}

Vector3 QuatToAxisAngleVector(const Quaternion& q)
{
    glm::quat g = glm::normalize(q.GetGLM());
    if (g.w < 0.0f)
        g = -g;
    const float sinHalf = std::sqrt(std::max(0.0f, g.x * g.x + g.y * g.y + g.z * g.z));
    if (sinHalf < 1e-6f)
        return Vector3(0.0f, 0.0f, 0.0f);
    const float angle = 2.0f * std::atan2(sinHalf, g.w);
    const float scale = angle / sinHalf;
    return Vector3(g.x * scale, g.y * scale, g.z * scale);
}

Quaternion AxisAngleVectorToQuat(const Vector3& rotVec)
{
    const float angle = rotVec.Length();
    if (!std::isfinite(angle) || angle < 1e-6f)
        return Quaternion::Identity();
    return Quaternion::FromAxisAngle(rotVec / angle, angle).Normalized();
}

} // namespace

const std::array<NekoBoneMeta, kNekoCanonicalBoneCount>& GetNekoBoneTable()
{
    static const std::array<NekoBoneMeta, kNekoCanonicalBoneCount> kTable = {{
        {HumanBone::Hips,          -1,  0, 0, "Hips",           "Body",      {0.0f, 0.96f, 0.0f},   {-180.0f, -180.0f, -180.0f}, {180.0f, 180.0f, 180.0f}},
        {HumanBone::Spine,          0,  1, 1, "Spine",          "Torso",     {0.0f, 0.10f, 0.0f},   {-45.0f, -45.0f, -35.0f},    {65.0f, 45.0f, 35.0f}},
        {HumanBone::Chest,          1,  2, 2, "Chest",          "Torso",     {0.0f, 0.18f, 0.0f},   {-40.0f, -45.0f, -30.0f},    {55.0f, 45.0f, 30.0f}},
        {HumanBone::UpperChest,     2,  3, 3, "Upper Chest",    "Torso",     {0.0f, 0.12f, 0.0f},   {-30.0f, -35.0f, -25.0f},    {40.0f, 35.0f, 25.0f}},
        {HumanBone::Neck,           3,  4, 4, "Neck",           "Head",      {0.0f, 0.15f, 0.0f},   {-45.0f, -60.0f, -40.0f},    {50.0f, 60.0f, 40.0f}},
        {HumanBone::Head,           4,  5, 5, "Head",           "Head",      {0.0f, 0.10f, 0.0f},   {-45.0f, -70.0f, -40.0f},    {45.0f, 70.0f, 40.0f}},
        {HumanBone::LeftShoulder,   3, 10, 4, "Left Shoulder",  "Left Arm",  {-0.05f, 0.10f, 0.0f}, {-25.0f, -35.0f, -25.0f},    {25.0f, 35.0f, 45.0f}},
        {HumanBone::LeftUpperArm,   6, 11, 5, "Left Upper Arm", "Left Arm",  {-0.13f, 0.0f, 0.0f},  {-135.0f, -95.0f, -135.0f},  {165.0f, 115.0f, 135.0f}},
        {HumanBone::LeftLowerArm,   7, 12, 6, "Left Lower Arm", "Left Arm",  {-0.28f, 0.0f, 0.0f},  {-150.0f, -90.0f, -145.0f},  {10.0f, 90.0f, 145.0f}},
        {HumanBone::LeftHand,       8, 13, 7, "Left Hand",      "Left Arm",  {-0.27f, 0.0f, 0.0f},  {-75.0f, -40.0f, -75.0f},    {75.0f, 40.0f, 75.0f}},
        {HumanBone::RightShoulder,  3,  6, 4, "Right Shoulder", "Right Arm", {0.05f, 0.10f, 0.0f},  {-25.0f, -35.0f, -45.0f},    {25.0f, 35.0f, 25.0f}},
        {HumanBone::RightUpperArm, 10,  7, 5, "Right Upper Arm","Right Arm", {0.13f, 0.0f, 0.0f},   {-135.0f, -115.0f, -135.0f}, {165.0f, 95.0f, 135.0f}},
        {HumanBone::RightLowerArm, 11,  8, 6, "Right Lower Arm","Right Arm", {0.28f, 0.0f, 0.0f},   {-150.0f, -90.0f, -145.0f},  {10.0f, 90.0f, 145.0f}},
        {HumanBone::RightHand,     12,  9, 7, "Right Hand",     "Right Arm", {0.27f, 0.0f, 0.0f},   {-75.0f, -40.0f, -75.0f},    {75.0f, 40.0f, 75.0f}},
        {HumanBone::LeftUpperLeg,   0, 18, 1, "Left Upper Leg", "Left Leg",  {-0.10f, 0.0f, 0.0f},  {-135.0f, -55.0f, -65.0f},   {35.0f, 55.0f, 45.0f}},
        {HumanBone::LeftLowerLeg,  14, 19, 2, "Left Lower Leg", "Left Leg",  {0.0f, -0.45f, 0.0f},  {-5.0f, -20.0f, -10.0f},     {145.0f, 20.0f, 10.0f}},
        {HumanBone::LeftFoot,      15, 20, 3, "Left Foot",      "Left Leg",  {0.0f, -0.45f, 0.0f},  {-55.0f, -35.0f, -30.0f},    {65.0f, 35.0f, 30.0f}},
        {HumanBone::LeftToes,      16, 21, 4, "Left Toes",      "Left Leg",  {0.0f, -0.05f, 0.10f}, {-45.0f, -15.0f, -15.0f},    {65.0f, 15.0f, 15.0f}},
        {HumanBone::RightUpperLeg,  0, 14, 1, "Right Upper Leg","Right Leg", {0.10f, 0.0f, 0.0f},   {-135.0f, -55.0f, -45.0f},   {35.0f, 55.0f, 65.0f}},
        {HumanBone::RightLowerLeg, 18, 15, 2, "Right Lower Leg","Right Leg", {0.0f, -0.45f, 0.0f},  {-5.0f, -20.0f, -10.0f},     {145.0f, 20.0f, 10.0f}},
        {HumanBone::RightFoot,     19, 16, 3, "Right Foot",     "Right Leg", {0.0f, -0.45f, 0.0f},  {-55.0f, -35.0f, -30.0f},    {65.0f, 35.0f, 30.0f}},
        {HumanBone::RightToes,     20, 17, 4, "Right Toes",     "Right Leg", {0.0f, -0.05f, 0.10f}, {-45.0f, -15.0f, -15.0f},    {65.0f, 15.0f, 15.0f}},
    }};
    return kTable;
}

int NekoBoneIndexFromHumanBone(HumanBone bone)
{
    const auto& table = GetNekoBoneTable();
    for (std::size_t i = 0; i < table.size(); ++i)
    {
        if (table[i].Bone == bone)
            return static_cast<int>(i);
    }
    return -1;
}

HumanBone NekoHumanBoneFromIndex(int index)
{
    const auto& table = GetNekoBoneTable();
    if (index < 0 || static_cast<std::size_t>(index) >= table.size())
        return HumanBone::None;
    return table[static_cast<std::size_t>(index)].Bone;
}

std::vector<HumanBone> GetBodyPartBones(Components::NekoBodyPart part)
{
    switch (part)
    {
    case Components::NekoBodyPart::WholeBody:
    {
        std::vector<HumanBone> all;
        all.reserve(kNekoCanonicalBoneCount);
        for (const auto& meta : GetNekoBoneTable())
            all.push_back(meta.Bone);
        return all;
    }
    case Components::NekoBodyPart::Upper:
        return {
            HumanBone::Spine, HumanBone::Chest, HumanBone::UpperChest,
            HumanBone::Neck, HumanBone::Head,
            HumanBone::LeftShoulder, HumanBone::LeftUpperArm, HumanBone::LeftLowerArm, HumanBone::LeftHand,
            HumanBone::RightShoulder, HumanBone::RightUpperArm, HumanBone::RightLowerArm, HumanBone::RightHand,
        };
    case Components::NekoBodyPart::Lower:
        return {
            HumanBone::Hips,
            HumanBone::LeftUpperLeg, HumanBone::LeftLowerLeg, HumanBone::LeftFoot, HumanBone::LeftToes,
            HumanBone::RightUpperLeg, HumanBone::RightLowerLeg, HumanBone::RightFoot, HumanBone::RightToes,
        };
    case Components::NekoBodyPart::LeftArm:
        return {
            HumanBone::LeftShoulder, HumanBone::LeftUpperArm, HumanBone::LeftLowerArm, HumanBone::LeftHand,
        };
    case Components::NekoBodyPart::RightArm:
        return {
            HumanBone::RightShoulder, HumanBone::RightUpperArm, HumanBone::RightLowerArm, HumanBone::RightHand,
        };
    case Components::NekoBodyPart::Head:
        return {HumanBone::Neck, HumanBone::Head};
    case Components::NekoBodyPart::Legs:
        return {
            HumanBone::LeftUpperLeg, HumanBone::LeftLowerLeg, HumanBone::LeftFoot, HumanBone::LeftToes,
            HumanBone::RightUpperLeg, HumanBone::RightLowerLeg, HumanBone::RightFoot, HumanBone::RightToes,
        };
    }
    return {};
}

Quaternion NekoEulerDegreesToQuat(const Vector3& degrees)
{
    const float rx = Mathematics::ToRadians(ClampFinite(degrees.x, -360.0f, 360.0f));
    const float ry = Mathematics::ToRadians(ClampFinite(degrees.y, -360.0f, 360.0f));
    const float rz = Mathematics::ToRadians(ClampFinite(degrees.z, -360.0f, 360.0f));
    const Quaternion qx = Quaternion::FromAxisAngle(Vector3(1.0f, 0.0f, 0.0f), rx);
    const Quaternion qy = Quaternion::FromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), ry);
    const Quaternion qz = Quaternion::FromAxisAngle(Vector3(0.0f, 0.0f, 1.0f), rz);
    return (qz * qy * qx).Normalized();
}

Vector3 NekoQuatToEulerDegrees(const Quaternion& q)
{
    const glm::quat g = glm::normalize(q.GetGLM());
    const float sinrCosp = 2.0f * (g.w * g.x + g.y * g.z);
    const float cosrCosp = 1.0f - 2.0f * (g.x * g.x + g.y * g.y);
    const float rollX = std::atan2(sinrCosp, cosrCosp);

    const float sinp = std::clamp(2.0f * (g.w * g.y - g.z * g.x), -1.0f, 1.0f);
    const float pitchY = std::asin(sinp);

    const float sinyCosp = 2.0f * (g.w * g.z + g.x * g.y);
    const float cosyCosp = 1.0f - 2.0f * (g.y * g.y + g.z * g.z);
    const float yawZ = std::atan2(sinyCosp, cosyCosp);

    return Vector3(
        Mathematics::ToDegrees(rollX),
        Mathematics::ToDegrees(pitchY),
        Mathematics::ToDegrees(yawZ));
}

NekoJointLimit GetDefaultJointLimit(HumanBone bone)
{
    NekoJointLimit limit;
    const int idx = NekoBoneIndexFromHumanBone(bone);
    if (idx >= 0)
    {
        const auto& meta = GetNekoBoneTable()[static_cast<std::size_t>(idx)];
        limit.Enabled = (bone != HumanBone::Hips);
        limit.MinDeg = meta.DefaultMinDeg;
        limit.MaxDeg = meta.DefaultMaxDeg;
    }
    return limit;
}

Quaternion ClampRotationToJointLimit(const Quaternion& rotation,
                                     const NekoJointLimit& limit,
                                     bool* outClamped)
{
    if (outClamped)
        *outClamped = false;
    if (!limit.Enabled)
        return rotation.Normalized();

    const Vector3 euler = NekoQuatToEulerDegrees(rotation);
    const float loX = std::min(limit.MinDeg.x, limit.MaxDeg.x);
    const float hiX = std::max(limit.MinDeg.x, limit.MaxDeg.x);
    const float loY = std::min(limit.MinDeg.y, limit.MaxDeg.y);
    const float hiY = std::max(limit.MinDeg.y, limit.MaxDeg.y);
    const float loZ = std::min(limit.MinDeg.z, limit.MaxDeg.z);
    const float hiZ = std::max(limit.MinDeg.z, limit.MaxDeg.z);

    const Vector3 clamped{
        std::clamp(euler.x, loX, hiX),
        std::clamp(euler.y, loY, hiY),
        std::clamp(euler.z, loZ, hiZ),
    };
    const bool didClamp =
        std::abs(clamped.x - euler.x) > 1e-3f ||
        std::abs(clamped.y - euler.y) > 1e-3f ||
        std::abs(clamped.z - euler.z) > 1e-3f;
    if (outClamped)
        *outClamped = didClamp;
    if (!didClamp)
        return rotation.Normalized();
    return NekoEulerDegreesToQuat(clamped);
}

void MirrorHumanoidPose(Animation::CanonicalHumanoidPose& pose, NekoMirrorMode mode)
{
    const Animation::CanonicalHumanoidPose src = pose;
    const auto& table = GetNekoBoneTable();

    if (mode == NekoMirrorMode::FlipPose && src.HasRootTranslation)
    {
        pose.SetRootTranslation(Vector3(-src.RootTranslation.x, src.RootTranslation.y, src.RootTranslation.z));
    }

    for (std::size_t i = 0; i < table.size(); ++i)
    {
        const auto& meta = table[i];
        const int mirrorIdx = meta.MirrorIndex;
        const bool isCenter = (mirrorIdx == static_cast<int>(i));
        const bool isLeft = (!isCenter && meta.RestOffset.x < 0.0f);
        const bool isRight = (!isCenter && meta.RestOffset.x > 0.0f);

        if (mode == NekoMirrorMode::LeftToRight && !isRight)
            continue;
        if (mode == NekoMirrorMode::RightToLeft && !isLeft)
            continue;

        const HumanBone sourceBone = table[static_cast<std::size_t>(mirrorIdx)].Bone;
        const std::size_t srcSlot = static_cast<std::size_t>(sourceBone);
        if (src.HasRotation[srcSlot] != 0u)
        {
            pose.SetRotation(meta.Bone, MirrorQuaternionX(src.GetRotation(sourceBone)));
        }
    }

    // Mirror canonical finger bone chains as well.
    constexpr std::size_t kFingerCountPerHand = 15u;
    const auto leftStart = static_cast<std::size_t>(HumanBone::LeftThumbProximal);
    const auto rightStart = static_cast<std::size_t>(HumanBone::RightThumbProximal);
    for (std::size_t f = 0; f < kFingerCountPerHand; ++f)
    {
        const auto lBone = static_cast<HumanBone>(leftStart + f);
        const auto rBone = static_cast<HumanBone>(rightStart + f);
        const std::size_t lSlot = leftStart + f;
        const std::size_t rSlot = rightStart + f;

        if (mode == NekoMirrorMode::LeftToRight && src.HasRotation[lSlot] != 0u)
            pose.SetRotation(rBone, MirrorQuaternionX(src.GetRotation(lBone)));
        else if (mode == NekoMirrorMode::RightToLeft && src.HasRotation[rSlot] != 0u)
            pose.SetRotation(lBone, MirrorQuaternionX(src.GetRotation(rBone)));
        else if (mode == NekoMirrorMode::FlipPose)
        {
            if (src.HasRotation[lSlot] != 0u)
                pose.SetRotation(rBone, MirrorQuaternionX(src.GetRotation(lBone)));
            if (src.HasRotation[rSlot] != 0u)
                pose.SetRotation(lBone, MirrorQuaternionX(src.GetRotation(rBone)));
        }
    }

    pose.Sanitize();
}

NekoHandPresetParams GetHandShapeParams(Components::NekoHandShapePreset preset)
{
    switch (preset)
    {
    case Components::NekoHandShapePreset::Relaxed:
        return {0.25f, 0.0f, {0.15f, 0.20f, 0.27f, 0.33f, 0.38f}, {0.0f, 0.0f, 0.0f, 0.0f, 0.0f}};
    case Components::NekoHandShapePreset::Fist:
        return {1.0f, 0.0f, {0.80f, 1.0f, 1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 0.0f, 0.0f}};
    case Components::NekoHandShapePreset::Open:
        return {0.0f, 0.35f, {0.0f, 0.0f, 0.0f, 0.0f, 0.0f}, {0.4f, 0.35f, 0.0f, -0.30f, -0.45f}};
    case Components::NekoHandShapePreset::Point:
        return {0.75f, 0.0f, {0.70f, 0.0f, 1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 0.0f, 0.0f}};
    case Components::NekoHandShapePreset::Grip:
        return {0.78f, 0.0f, {0.75f, 0.72f, 0.78f, 0.82f, 0.86f}, {0.0f, 0.0f, 0.0f, 0.0f, 0.0f}};
    case Components::NekoHandShapePreset::Peace:
        return {0.55f, 0.55f, {0.80f, 0.0f, 0.0f, 1.0f, 1.0f}, {0.0f, 0.60f, -0.50f, 0.0f, 0.0f}};
    case Components::NekoHandShapePreset::Pinch:
        return {0.50f, 0.0f, {0.65f, 0.68f, 0.15f, 0.12f, 0.10f}, {0.10f, -0.15f, 0.0f, 0.0f, 0.0f}};
    }
    return {};
}

void ApplyHandShapeToPose(Animation::CanonicalHumanoidPose& pose,
                          bool isLeft,
                          Components::NekoHandShapePreset preset,
                          float curlOverride,
                          float spreadOverride)
{
    const NekoHandPresetParams base = GetHandShapeParams(preset);
    const float curlFactor = ClampFinite(curlOverride, 0.0f, 1.0f);
    const float spreadDelta = ClampFinite(spreadOverride, -1.0f, 1.0f);
    const float curlRatio = (base.Curl > 1e-3f) ? (curlFactor / base.Curl) : (1.0f + curlFactor);
    const float sideSign = isLeft ? 1.0f : -1.0f;

    constexpr std::array<float, 3> kFingerJointDeg = {72.0f, 92.0f, 62.0f};
    constexpr std::array<float, 3> kThumbJointDeg = {22.0f, 35.0f, 48.0f};
    constexpr std::array<float, 5> kSpreadDeg = {24.0f, 18.0f, 12.0f, -14.0f, -22.0f};

    const auto startBone = static_cast<std::size_t>(
        isLeft ? HumanBone::LeftThumbProximal : HumanBone::RightThumbProximal);

    for (std::size_t f = 0; f < 5u; ++f)
    {
        const float rawBend = (base.Curl > 1e-3f)
                                  ? std::clamp(base.FingerBends[f] * curlRatio, 0.0f, 1.1f)
                                  : std::clamp(base.FingerBends[f] + curlFactor, 0.0f, 1.1f);
        const float spread = std::clamp(base.FingerSpreads[f] + spreadDelta * (f == 2u ? 0.0f : 1.0f), -1.0f, 1.0f);
        const auto& jointDeg = (f == 0u) ? kThumbJointDeg : kFingerJointDeg;

        for (std::size_t j = 0; j < 3u; ++j)
        {
            const auto bone = static_cast<HumanBone>(startBone + f * 3u + j);
            const float bendRad = Mathematics::ToRadians(rawBend * jointDeg[j]);
            const float fanRad = (j == 0u) ? Mathematics::ToRadians(spread * kSpreadDeg[f] * sideSign) : 0.0f;
            const Quaternion qBend = Quaternion::FromAxisAngle(Vector3(0.0f, 0.0f, sideSign), bendRad);
            const Quaternion qFan = Quaternion::FromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), fanRad);
            pose.SetRotation(bone, (qFan * qBend).Normalized());
        }
    }
}

Quaternion StepNekoSpring(const NekoSpringConfig& config,
                          NekoSpringRuntime& runtime,
                          const Quaternion& targetRot,
                          float dtSeconds)
{
    const Quaternion unitTarget = targetRot.Normalized();
    if (!config.Enabled || !std::isfinite(dtSeconds) || dtSeconds <= 1e-6f)
    {
        runtime.PrevTargetRot = unitTarget;
        runtime.HasPrev = true;
        return unitTarget;
    }

    const float dt = std::clamp(dtSeconds, 0.0f, 0.05f);
    const float stiffness = ClampFinite(config.Stiffness, 1.0f, 200.0f);
    const float damping = ClampFinite(config.Damping, 0.1f, 40.0f);
    const float gravity = ClampFinite(config.Gravity, -20.0f, 20.0f);
    const float drag = ClampFinite(config.Drag, 0.0f, 1.0f);

    if (runtime.HasPrev)
    {
        const Quaternion targetDelta = (runtime.PrevTargetRot.Conjugated() * unitTarget).Normalized();
        const Vector3 deltaVec = QuatToAxisAngleVector(targetDelta);
        // Inertial lag opposes sudden target motion so trailing bones follow through.
        runtime.AngleOffsetRad = runtime.AngleOffsetRad - deltaVec;
    }
    runtime.PrevTargetRot = unitTarget;
    runtime.HasPrev = true;

    const Vector3 gravityTorque(gravity * 0.03f, 0.0f, 0.0f);
    const Vector3 accel =
        (runtime.AngleOffsetRad * (-stiffness)) +
        (runtime.AngularVelocityRad * (-damping)) +
        gravityTorque;

    runtime.AngularVelocityRad = runtime.AngularVelocityRad + accel * dt;
    const float dragScale = std::max(0.0f, 1.0f - drag * dt * 10.0f);
    runtime.AngularVelocityRad = runtime.AngularVelocityRad * dragScale;
    runtime.AngleOffsetRad = runtime.AngleOffsetRad + runtime.AngularVelocityRad * dt;

    const float offsetMag = runtime.AngleOffsetRad.Length();
    if (offsetMag > kMaxSpringAngleRad)
        runtime.AngleOffsetRad = runtime.AngleOffsetRad * (kMaxSpringAngleRad / offsetMag);

    const Quaternion springDelta = AxisAngleVectorToQuat(runtime.AngleOffsetRad);
    return (unitTarget * springDelta).Normalized();
}

void DecomposeSwingTwist(const Quaternion& rotation,
                         const Vector3& unitAxis,
                         Quaternion& outSwing,
                         Quaternion& outTwist)
{
    const Vector3 axis = unitAxis.NormalizeOr(Vector3(0.0f, 1.0f, 0.0f));
    const glm::quat q = glm::normalize(rotation.GetGLM());
    const Vector3 r(q.x, q.y, q.z);
    const Vector3 proj = axis * Vector3::Dot(r, axis);
    const float twistLenSq = q.w * q.w + proj.LengthSquared();
    if (twistLenSq < 1e-8f)
    {
        outTwist = Quaternion::Identity();
        outSwing = Quaternion(q);
        return;
    }
    outTwist = Quaternion(q.w, proj.x, proj.y, proj.z).Normalized();
    outSwing = (Quaternion(q) * outTwist.Conjugated()).Normalized();
}

Quaternion ComputeHelperBoneDrive(const NekoHelperBoneConfig& config,
                                  const Quaternion& baseRot,
                                  const Quaternion& driverRot)
{
    if (!config.Enabled)
        return baseRot.Normalized();

    Quaternion swing;
    Quaternion twist;
    DecomposeSwingTwist(driverRot, config.TwistAxis, swing, twist);

    const float twistW = ClampFinite(config.TwistRatio, 0.0f, 1.0f);
    const float swingW = ClampFinite(config.SwingRatio, 0.0f, 1.0f);
    const Quaternion partialTwist = Quaternion::Slerp(Quaternion::Identity(), twist, twistW);
    const Quaternion partialSwing = Quaternion::Slerp(Quaternion::Identity(), swing, swingW);
    return (baseRot * partialSwing * partialTwist).Normalized();
}

std::array<NekoHelperBoneConfig, kNekoCanonicalBoneCount> BuildDefaultHelperConfigs(bool enabled)
{
    std::array<NekoHelperBoneConfig, kNekoCanonicalBoneCount> configs{};
    auto setHelper = [&](HumanBone bone, HumanBone driver, float twistRatio, float swingRatio, Vector3 axis) {
        const int idx = NekoBoneIndexFromHumanBone(bone);
        if (idx < 0)
            return;
        NekoHelperBoneConfig& cfg = configs[static_cast<std::size_t>(idx)];
        cfg.Enabled = enabled;
        cfg.DriverBone = driver;
        cfg.TwistRatio = twistRatio;
        cfg.SwingRatio = swingRatio;
        cfg.TwistAxis = axis;
    };

    setHelper(HumanBone::LeftLowerArm, HumanBone::LeftHand, 0.50f, 0.0f, Vector3(-1.0f, 0.0f, 0.0f));
    setHelper(HumanBone::RightLowerArm, HumanBone::RightHand, 0.50f, 0.0f, Vector3(1.0f, 0.0f, 0.0f));
    setHelper(HumanBone::LeftUpperArm, HumanBone::LeftLowerArm, 0.33f, 0.0f, Vector3(-1.0f, 0.0f, 0.0f));
    setHelper(HumanBone::RightUpperArm, HumanBone::RightLowerArm, 0.33f, 0.0f, Vector3(1.0f, 0.0f, 0.0f));
    setHelper(HumanBone::LeftUpperLeg, HumanBone::LeftLowerLeg, 0.33f, 0.0f, Vector3(0.0f, -1.0f, 0.0f));
    setHelper(HumanBone::RightUpperLeg, HumanBone::RightLowerLeg, 0.33f, 0.0f, Vector3(0.0f, -1.0f, 0.0f));
    return configs;
}

const char* NekoStatePresetName(Components::NekoAnimatorStatePreset preset)
{
    switch (preset)
    {
    case Components::NekoAnimatorStatePreset::Idle: return "Idle";
    case Components::NekoAnimatorStatePreset::Alert: return "Alert";
    case Components::NekoAnimatorStatePreset::Wave: return "Wave";
    case Components::NekoAnimatorStatePreset::Crouch: return "Crouch";
    }
    return "Idle";
}

const char* NekoCharacterPresetName(Components::NekoCharacterPreset preset)
{
    switch (preset)
    {
    case Components::NekoCharacterPreset::Mannequin: return "Mannequin";
    case Components::NekoCharacterPreset::Ninja: return "Ninja";
    case Components::NekoCharacterPreset::Pumpkin: return "Pumpkin";
    }
    return "Mannequin";
}

const char* NekoPropPresetName(Components::NekoPropPreset preset)
{
    switch (preset)
    {
    case Components::NekoPropPreset::None: return "None";
    case Components::NekoPropPreset::Sword: return "Sword";
    }
    return "None";
}

const char* NekoHandShapePresetName(Components::NekoHandShapePreset preset)
{
    switch (preset)
    {
    case Components::NekoHandShapePreset::Relaxed: return "Relaxed";
    case Components::NekoHandShapePreset::Fist: return "Fist";
    case Components::NekoHandShapePreset::Open: return "Open";
    case Components::NekoHandShapePreset::Point: return "Point";
    case Components::NekoHandShapePreset::Grip: return "Grip";
    case Components::NekoHandShapePreset::Peace: return "Peace";
    case Components::NekoHandShapePreset::Pinch: return "Pinch";
    }
    return "Relaxed";
}

const char* NekoEasingModeName(Components::NekoEasingMode mode)
{
    switch (mode)
    {
    case Components::NekoEasingMode::Linear: return "Linear";
    case Components::NekoEasingMode::EaseIn: return "EaseIn";
    case Components::NekoEasingMode::EaseOut: return "EaseOut";
    case Components::NekoEasingMode::EaseInOut: return "EaseInOut";
    case Components::NekoEasingMode::Step: return "Step";
    }
    return "EaseInOut";
}

const char* NekoActionToolName(Components::NekoActionTool tool)
{
    switch (tool)
    {
    case Components::NekoActionTool::SpinOrFlip: return "Spin or flip";
    case Components::NekoActionTool::Speed: return "Speed";
    case Components::NekoActionTool::PauseOnHit: return "Pause on a hit";
    case Components::NekoActionTool::CutOut: return "Cut out";
    case Components::NekoActionTool::Travel: return "Travel";
    case Components::NekoActionTool::FaceAnotherWay: return "Face another way";
    case Components::NekoActionTool::BorrowFromAnother: return "Borrow from another";
    case Components::NekoActionTool::JoinAnother: return "Join another";
    case Components::NekoActionTool::HoldStill: return "Hold still";
    case Components::NekoActionTool::FindFastestMoment: return "Find the fastest moment";
    }
    return "Spin or flip";
}

const char* NekoBodyPartName(Components::NekoBodyPart part)
{
    switch (part)
    {
    case Components::NekoBodyPart::WholeBody: return "Whole Body";
    case Components::NekoBodyPart::Upper: return "Upper";
    case Components::NekoBodyPart::Lower: return "Lower";
    case Components::NekoBodyPart::LeftArm: return "Left Arm";
    case Components::NekoBodyPart::RightArm: return "Right Arm";
    case Components::NekoBodyPart::Head: return "Head";
    case Components::NekoBodyPart::Legs: return "Legs";
    }
    return "Whole Body";
}

void NekoAnimatorEvaluator::RegisterState(NekoAnimatorState state)
{
    if (state.Name.empty())
        return;
    state.BasePose.Sanitize();
    if (!std::isfinite(state.BreathingAmplitudeRadians))
        state.BreathingAmplitudeRadians = 0.0f;
    if (!std::isfinite(state.BreathingFrequencyHz) || state.BreathingFrequencyHz < 0.0f)
        state.BreathingFrequencyHz = 0.0f;

    const std::string key = state.Name;
    if (m_CurrentState.empty())
        m_CurrentState = key;
    m_States.InsertOrAssign(key, std::move(state));
}

bool NekoAnimatorEvaluator::HasState(std::string_view name) const
{
    return m_States.Find(std::string(name)) != nullptr;
}

bool NekoAnimatorEvaluator::TransitionTo(std::string_view name, float blendDurationSeconds)
{
    const std::string target(name);
    if (m_States.Find(target) == nullptr)
        return false;
    if (target == m_CurrentState && !m_IsTransitioning)
        return true;

    const float duration = std::isfinite(blendDurationSeconds) ? std::max(0.0f, blendDurationSeconds) : 0.0f;
    m_PreviousState = m_CurrentState;
    m_CurrentState = target;
    m_TransitionElapsed = 0.0f;
    m_TransitionDuration = duration;
    m_IsTransitioning = duration > 1e-6f && !m_PreviousState.empty() && m_PreviousState != m_CurrentState;
    return true;
}

void NekoAnimatorEvaluator::Advance(float deltaSeconds)
{
    if (!std::isfinite(deltaSeconds) || deltaSeconds <= 0.0f)
        return;
    m_ElapsedSeconds += deltaSeconds;
    if (m_IsTransitioning)
    {
        m_TransitionElapsed += deltaSeconds;
        if (m_TransitionElapsed >= m_TransitionDuration)
        {
            m_TransitionElapsed = m_TransitionDuration;
            m_IsTransitioning = false;
        }
    }
}

void NekoAnimatorEvaluator::SetProceduralParameters(const NekoProceduralParameters& parameters)
{
    m_Procedural.HeadYawRadians = ClampFinite(parameters.HeadYawRadians, -kMaxHeadYawRadians, kMaxHeadYawRadians);
    m_Procedural.HeadPitchRadians = ClampFinite(parameters.HeadPitchRadians, -kMaxHeadPitchRadians, kMaxHeadPitchRadians);
    m_Procedural.SpineLeanRadians = ClampFinite(parameters.SpineLeanRadians, -kMaxSpineLeanRadians, kMaxSpineLeanRadians);
}

void NekoAnimatorEvaluator::ApplyProceduralLayer(Animation::CanonicalHumanoidPose& inOutPose) const
{
    if (std::abs(m_Procedural.SpineLeanRadians) > 1e-6f)
    {
        const Quaternion spineDelta = Quaternion::FromAxisAngle(
            Vector3(1.0f, 0.0f, 0.0f), m_Procedural.SpineLeanRadians);
        ComposeRotation(inOutPose, HumanBone::Spine, spineDelta);
    }

    if (std::abs(m_Procedural.HeadYawRadians) > 1e-6f || std::abs(m_Procedural.HeadPitchRadians) > 1e-6f)
    {
        const Quaternion yaw = Quaternion::FromAxisAngle(
            Vector3(0.0f, 1.0f, 0.0f), m_Procedural.HeadYawRadians);
        const Quaternion pitch = Quaternion::FromAxisAngle(
            Vector3(1.0f, 0.0f, 0.0f), m_Procedural.HeadPitchRadians);
        ComposeRotation(inOutPose, HumanBone::Head, yaw * pitch);
    }
}

bool NekoAnimatorEvaluator::Evaluate(Animation::CanonicalHumanoidPose& outPose) const
{
    const NekoAnimatorState* current = m_States.Find(m_CurrentState);
    if (!current)
    {
        outPose.Reset();
        return false;
    }

    Animation::CanonicalHumanoidPose currentPose = current->BasePose;
    if (std::abs(current->BreathingAmplitudeRadians) > 1e-6f && current->BreathingFrequencyHz > 0.0f)
    {
        const float wave = std::sin(m_ElapsedSeconds * kTwoPi * current->BreathingFrequencyHz);
        const Quaternion chestDelta = Quaternion::FromAxisAngle(
            Vector3(1.0f, 0.0f, 0.0f), wave * current->BreathingAmplitudeRadians);
        ComposeRotation(currentPose, HumanBone::Chest, chestDelta);
    }

    if (m_IsTransitioning && m_TransitionDuration > 1e-6f)
    {
        if (const NekoAnimatorState* previous = m_States.Find(m_PreviousState))
        {
            const float alpha = std::clamp(m_TransitionElapsed / m_TransitionDuration, 0.0f, 1.0f);
            Animation::CanonicalHumanoidPose::Blend(previous->BasePose, currentPose, alpha, outPose);
        }
        else
        {
            outPose = currentPose;
        }
    }
    else
    {
        outPose = currentPose;
    }

    ApplyProceduralLayer(outPose);
    outPose.Sanitize();
    return true;
}

} // namespace GameEngine::NekoAnimator
