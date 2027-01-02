#include "AjianMotionGizmo.h"

#include "AjianExport.h"
#include "AjianGaitController.h"
#include "AjianMotionComponent.h"

#include "Animation/Humanoid/CanonicalHumanoidPose.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Mathematics/Angle.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "SceneView/SceneViewGizmos.h"
#include "Types/Color.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace GameEngine::AjianMotion
{
namespace
{

using Editor::SceneTools::GizmoLineBatch;
using Editor::SceneTools::GizmoPoint;
using Editor::SceneTools::GizmoRenderContext;
using Mathematics::Quaternion;
using Mathematics::Vector3;

constexpr float kPathThickness = 1.8f;
constexpr float kSkeletonThickness = 2.0f;
constexpr float kSparseThickness = 1.6f;
constexpr float kTrailThickness = 1.8f;
constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;
constexpr std::size_t kCoreBodyJointCount = 21u;

bool ResolveEntityPose(const ECS::World& world,
                       ECS::EntityHandle entity,
                       Mathematics::WorldPosition& outPos,
                       Quaternion& outRot,
                       float& outUniformScale)
{
    outPos = Mathematics::WorldPosition{};
    outRot = Quaternion::Identity();
    outUniformScale = 1.0f;

    if (const auto* worldXf = world.GetComponent<Components::WorldTransform>(entity);
        worldXf && worldXf->HoldsPose(world.HasComponent<Components::Transform>(entity)))
    {
        outPos = worldXf->Position;
        const glm::mat3& m = worldXf->Basis.GetGLM();
        const float sx = glm::length(m[0]);
        const float sy = glm::length(m[1]);
        const float sz = glm::length(m[2]);
        outUniformScale = std::max(0.01f, (sx + sy + sz) / 3.0f);
        if (sx > 1e-5f && sy > 1e-5f && sz > 1e-5f)
        {
            const glm::mat3 rotMat(m[0] / sx, m[1] / sy, m[2] / sz);
            outRot = Quaternion(glm::normalize(glm::quat_cast(rotMat)));
        }
        else if (const auto* xf = world.GetComponent<Components::Transform>(entity))
        {
            outRot = xf->GetRotation().Normalized();
        }
        return true;
    }

    if (const auto* xf = world.GetComponent<Components::Transform>(entity))
    {
        outPos = xf->Position;
        outRot = xf->GetRotation().Normalized();
        const Vector3 s = xf->GetScale();
        outUniformScale = std::max(0.01f, (std::abs(s.x) + std::abs(s.y) + std::abs(s.z)) / 3.0f);
        return true;
    }
    return false;
}

void EvaluateStridePathPoint(const Components::AjianMotion& comp,
                             float distanceMeters,
                             Vector3& outLocalPos,
                             Vector3& outLocalTangent)
{
    const float rateDeg = std::clamp(std::abs(comp.TurnRateDegreesPerSec), 15.0f, 180.0f);
    const float curvature = Mathematics::ToRadians(rateDeg) * 0.24f;
    if (comp.TravelDirection == Components::AjianTravelDirection::Straight || curvature < 1e-4f)
    {
        outLocalPos = Vector3(0.0f, 0.015f, distanceMeters);
        outLocalTangent = Vector3(0.0f, 0.0f, 1.0f);
        return;
    }

    const float sign = (comp.TravelDirection == Components::AjianTravelDirection::TurnLeft) ? 1.0f : -1.0f;
    const float radius = 1.0f / curvature;
    const float theta = distanceMeters * curvature;
    const float x = sign * radius * (1.0f - std::cos(theta));
    const float z = radius * std::sin(theta);
    outLocalPos = Vector3(x, 0.015f, z);
    outLocalTangent = Vector3(sign * std::sin(theta), 0.0f, std::cos(theta)).NormalizeOrZero();
}

void DrawCrosshair(GizmoLineBatch& batch,
                   const GizmoPoint& center,
                   const Quaternion& rot,
                   float armLen)
{
    const Vector3 rx = rot.Rotate(Vector3(armLen, 0.0f, 0.0f));
    const Vector3 ry = rot.Rotate(Vector3(0.0f, armLen, 0.0f));
    const Vector3 rz = rot.Rotate(Vector3(0.0f, 0.0f, armLen));
    batch.AddLine(center - rx, center + rx);
    batch.AddLine(center - ry, center + ry);
    batch.AddLine(center - rz, center + rz);
}

void ComputeCoreJointWorldPositions(const Animation::CanonicalHumanoidPose& pose,
                                    std::array<Vector3, kCoreBodyJointCount>& outPos)
{
    const auto table = GetAjianJointTable51();
    std::array<Quaternion, kCoreBodyJointCount> worldRot;
    for (std::size_t i = 0; i < kCoreBodyJointCount && i < table.size(); ++i)
    {
        const AjianJointDescriptor& desc = table[i];
        const Quaternion localRot = pose.GetRotation(desc.Bone).Normalized();
        if (desc.ParentJointIndex < 0)
        {
            outPos[i] = pose.HasRootTranslation ? pose.RootTranslation : desc.RestOffsetMeters;
            worldRot[i] = localRot;
        }
        else
        {
            const std::size_t p = static_cast<std::size_t>(desc.ParentJointIndex);
            outPos[i] = outPos[p] + worldRot[p].Rotate(desc.RestOffsetMeters);
            worldRot[i] = (worldRot[p] * localRot).Normalized();
        }
    }
}

} // namespace

void DrawAjianMotionGizmo(GizmoRenderContext& context,
                          const ECS::World& world,
                          ECS::EntityHandle entity)
{
    const auto* comp = world.GetComponent<Components::AjianMotion>(entity);
    if (!comp || !comp->Enabled)
        return;

    Mathematics::WorldPosition worldPos{};
    Quaternion rot = Quaternion::Identity();
    float uniformScale = 1.0f;
    if (!ResolveEntityPose(world, entity, worldPos, rot, uniformScale))
        return;

    const GizmoPoint origin = context.ToDrawFrame(worldPos);
    const Vector3 worldUp = rot.Rotate(Vector3(0.0f, 1.0f, 0.0f)).NormalizeOrZero();
    const auto toWorld = [&](const Vector3& local) -> GizmoPoint {
        return origin + rot.Rotate(local * uniformScale);
    };

    // 1. Live 3D stride path curve and ground footstep strike rings.
    if (comp->ShowSceneryPath)
    {
        constexpr int kPathSegments = 24;
        const float stride = std::clamp(std::isfinite(comp->StrideLength) ? comp->StrideLength : 0.72f, 0.25f, 2.0f);
        const float pathLength = std::max(2.6f, stride * 4.2f);
        const Color kPathColor(0.32f, 0.86f, 0.84f, 0.90f);

        {
            GizmoLineBatch pathBatch(context, kPathColor, kPathThickness);
            Vector3 prevLocal;
            Vector3 prevTan;
            EvaluateStridePathPoint(*comp, 0.0f, prevLocal, prevTan);
            GizmoPoint prevPt = toWorld(prevLocal);

            for (int i = 1; i <= kPathSegments; ++i)
            {
                const float d = pathLength * (static_cast<float>(i) / static_cast<float>(kPathSegments));
                Vector3 curLocal;
                Vector3 curTan;
                EvaluateStridePathPoint(*comp, d, curLocal, curTan);
                const GizmoPoint curPt = toWorld(curLocal);
                pathBatch.AddLine(prevPt, curPt);
                prevPt = curPt;
                prevLocal = curLocal;
                prevTan = curTan;
            }

            // Direction arrowhead at tip of stride path.
            const Vector3 side = Vector3::Cross(Vector3(0.0f, 1.0f, 0.0f), prevTan).NormalizeOrZero();
            const GizmoPoint tip = toWorld(prevLocal);
            pathBatch.AddLine(tip, toWorld(prevLocal - prevTan * 0.22f + side * 0.12f));
            pathBatch.AddLine(tip, toWorld(prevLocal - prevTan * 0.22f - side * 0.12f));
        }

        // Alternating left/right footstep strike rings along the travel curve.
        const float phaseNorm = std::fmod(std::max(0.0f, comp->ActivePhaseRadians), kTwoPi) / kTwoPi;
        const int activeStepIdx = (phaseNorm < 0.5f) ? 1 : 2;
        const float stepSpacing = std::max(0.32f, stride * 0.65f);
        const int stepCount = std::clamp(static_cast<int>(pathLength / stepSpacing), 3, 7);
        for (int s = 1; s <= stepCount; ++s)
        {
            const float d = static_cast<float>(s) * stepSpacing;
            Vector3 centerLocal;
            Vector3 tanLocal;
            EvaluateStridePathPoint(*comp, d, centerLocal, tanLocal);
            const Vector3 sideLocal = Vector3::Cross(Vector3(0.0f, 1.0f, 0.0f), tanLocal).NormalizeOrZero();
            const float footSign = ((s % 2) == 1) ? -1.0f : 1.0f;
            const Vector3 ringLocal = centerLocal + sideLocal * (footSign * 0.13f);
            const bool isActive = (s == activeStepIdx);
            const Color ringColor = isActive
                ? Color(1.0f, 0.80f, 0.28f, 0.96f)
                : ((footSign < 0.0f) ? Color(0.36f, 0.82f, 0.98f, 0.72f) : Color(0.95f, 0.56f, 0.42f, 0.72f));
            context.DrawWireCircle(toWorld(ringLocal), worldUp, (isActive ? 0.115f : 0.085f) * uniformScale,
                                   ringColor, isActive ? 2.0f : 1.3f);
        }
    }

    // Evaluate live canonical pose for skeleton overlay and sparse anchors.
    Animation::CanonicalHumanoidPose livePose;
    EvaluateComponentPose(*comp, comp->ElapsedSeconds, livePose);
    std::array<Vector3, kCoreBodyJointCount> jointLocal{};
    ComputeCoreJointWorldPositions(livePose, jointLocal);

    // 2. Live 3D skeleton rig lines.
    if (comp->ShowSkeleton)
    {
        const auto table = GetAjianJointTable51();
        const Color boneColor = comp->ShowActor
            ? Color(0.42f, 0.90f, 0.86f, 0.88f)
            : Color(0.55f, 0.96f, 0.92f, 1.0f);
        {
            GizmoLineBatch skelBatch(context, boneColor, kSkeletonThickness);
            for (std::size_t i = 1; i < kCoreBodyJointCount && i < table.size(); ++i)
            {
                const std::int32_t parent = table[i].ParentJointIndex;
                if (parent >= 0 && static_cast<std::size_t>(parent) < kCoreBodyJointCount)
                    skelBatch.AddLine(toWorld(jointLocal[static_cast<std::size_t>(parent)]), toWorld(jointLocal[i]));
            }
        }

        // Key joint markers (hips, head, hands, feet).
        constexpr std::array<std::size_t, 6> kKeyJoints = {0u, 5u, 9u, 13u, 16u, 20u};
        const Color markerColor(0.95f, 0.95f, 0.98f, 0.85f);
        for (std::size_t idx : kKeyJoints)
            context.DrawWireSphere(toWorld(jointLocal[idx]), 0.028f * uniformScale, markerColor, 1.2f);
    }

    // 3. Prop / wrist motion trail when ShowPropTrail is enabled.
    if (comp->ShowPropTrail)
    {
        const AjianSkillPreset* preset =
            comp->UseSkillPreset ? FindAjianSkillByIndex(comp->SkillPresetIndex) : nullptr;
        const AjianGaitParams params = ExtractGaitParamsFromComponent(*comp);
        constexpr int kTrailSamples = 28;
        const float startT = std::max(0.0f, comp->ElapsedSeconds - 1.2f);
        const float endT = comp->ElapsedSeconds + 0.35f;
        const Color trailColor(0.98f, 0.74f, 0.24f, 0.92f);

        GizmoLineBatch trailBatch(context, trailColor, kTrailThickness);
        GizmoPoint prev = toWorld(SamplePropTrailPoint(preset, params, startT));
        for (int i = 1; i <= kTrailSamples; ++i)
        {
            const float alpha = static_cast<float>(i) / static_cast<float>(kTrailSamples);
            const float sampleT = startT + (endT - startT) * alpha;
            const GizmoPoint next = toWorld(SamplePropTrailPoint(preset, params, sampleT));
            trailBatch.AddLine(prev, next);
            prev = next;
        }
        context.DrawWireSphere(toWorld(SamplePropTrailPoint(preset, params, comp->ElapsedSeconds)),
                               0.042f * uniformScale, Color(1.0f, 0.88f, 0.42f, 0.98f), 1.8f);
    }

    // 4. Sparse pose reconstruction targets, crosshairs, reach vectors, and 7/13/21 density rings.
    if (comp->SparseReconstructionMode)
    {
        struct SparseTargetDraw
        {
            Vector3 TargetLocal;
            std::size_t AnchorJointIdx;
            Color Tint;
        };
        const std::array<SparseTargetDraw, 5> targets = {{
            {comp->SparseHeadTarget, 0u, Color(0.98f, 0.84f, 0.30f, 0.96f)},
            {comp->SparseLeftHandTarget, 7u, Color(0.32f, 0.86f, 0.98f, 0.96f)},
            {comp->SparseRightHandTarget, 11u, Color(0.98f, 0.52f, 0.38f, 0.96f)},
            {comp->SparseLeftFootTarget, 14u, Color(0.38f, 0.92f, 0.64f, 0.96f)},
            {comp->SparseRightFootTarget, 18u, Color(0.94f, 0.66f, 0.34f, 0.96f)},
        }};

        for (const SparseTargetDraw& item : targets)
        {
            const GizmoPoint targetPt = toWorld(item.TargetLocal);
            const GizmoPoint anchorPt = toWorld(jointLocal[item.AnchorJointIdx]);
            context.DrawWireSphere(targetPt, 0.052f * uniformScale, item.Tint, kSparseThickness);
            GizmoLineBatch batch(context, item.Tint, kSparseThickness);
            DrawCrosshair(batch, targetPt, rot, 0.085f * uniformScale);
            batch.AddLine(anchorPt, targetPt);
        }

        // Ground density rings representing 7 / 13 / 21 sparse input pose mode.
        const int ringCount = (comp->SparsePoseCount == Components::AjianSparseInputDensity::Poses21)
                                  ? 3
                                  : (comp->SparsePoseCount == Components::AjianSparseInputDensity::Poses13 ? 2 : 1);
        const Color densityColor(0.68f, 0.58f, 0.98f, 0.82f);
        for (int r = 0; r < ringCount; ++r)
        {
            const float radius = (0.36f + static_cast<float>(r) * 0.10f) * uniformScale;
            context.DrawWireCircle(toWorld(Vector3(0.0f, 0.02f, 0.0f)), worldUp, radius, densityColor, 1.4f);
        }
    }
}

} // namespace GameEngine::AjianMotion
