#include "KimodoMotionGizmo.h"

#include "KimodoConstraintSolver.h"
#include "KimodoMotionComponent.h"

#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "SceneView/SceneViewGizmos.h"
#include "Types/Color.h"
#include "Types/FlatMap.h"
#include "Types/Fnv1a.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <vector>

namespace GameEngine::KimodoMotion
{
namespace
{

using Editor::SceneTools::DrawCircleInto;
using Editor::SceneTools::GizmoLineBatch;
using Editor::SceneTools::GizmoPoint;
using Editor::SceneTools::GizmoRenderContext;
using Mathematics::Quaternion;
using Mathematics::Vector3;

constexpr float kDegToRad = std::numbers::pi_v<float> / 180.0f;
constexpr float kGroundLift = 0.02f;
constexpr float kFootRingLift = 0.025f;
constexpr size_t kMaxCachedClips = 32u;

struct CachedGizmoClip
{
    uint32 Revision = 0u;
    KimodoMotionClip Clip;
};

FlatMap<uint64_t, CachedGizmoClip>& ClipCache()
{
    static FlatMap<uint64_t, CachedGizmoClip> s_Cache;
    return s_Cache;
}

const KimodoMotionClip& GetOrBuildClip(const ECS::World& world,
                                       ECS::EntityHandle entity,
                                       const Components::KimodoMotion& comp)
{
    uint64_t key = Hashing::HashCombine(Hashing::kFnv1a64OffsetBasis, world.GetWorldId());
    key = Hashing::HashCombine(key, entity.Bits());

    auto& cache = ClipCache();
    if (CachedGizmoClip* existing = cache.Find(key))
    {
        if (existing->Revision == comp.DirtyRevision && !existing->Clip.Frames.empty())
            return existing->Clip;
        existing->Clip = GenerateKimodoMotion(BuildKimodoRequestFromComponent(comp));
        existing->Revision = comp.DirtyRevision;
        return existing->Clip;
    }

    if (cache.Size() >= kMaxCachedClips)
        cache.Clear();

    CachedGizmoClip created;
    created.Revision = comp.DirtyRevision;
    created.Clip = GenerateKimodoMotion(BuildKimodoRequestFromComponent(comp));
    return cache.InsertOrAssign(key, std::move(created)).Clip;
}

void DrawHeadingArrow(GizmoLineBatch& batch,
                      const auto& toGizmo,
                      float x,
                      float y,
                      float z,
                      float headingRad,
                      float length)
{
    const float fx = std::sin(headingRad);
    const float fz = std::cos(headingRad);
    const float px = fz;
    const float pz = -fx;

    const GizmoPoint base = toGizmo(Vector3(x, y, z));
    const GizmoPoint tip = toGizmo(Vector3(x + fx * length, y, z + fz * length));
    const float back = length * 0.34f;
    const float wing = length * 0.22f;
    const GizmoPoint wingL = toGizmo(Vector3(x + fx * (length - back) + px * wing, y, z + fz * (length - back) + pz * wing));
    const GizmoPoint wingR = toGizmo(Vector3(x + fx * (length - back) - px * wing, y, z + fz * (length - back) - pz * wing));

    batch.AddLine(base, tip);
    batch.AddLine(tip, wingL);
    batch.AddLine(tip, wingR);
}

void DrawCrosshair3D(GizmoLineBatch& batch,
                     const auto& toGizmo,
                     const Vector3& center,
                     float halfSize)
{
    batch.AddLine(toGizmo(center + Vector3(-halfSize, 0.0f, 0.0f)), toGizmo(center + Vector3(halfSize, 0.0f, 0.0f)));
    batch.AddLine(toGizmo(center + Vector3(0.0f, -halfSize, 0.0f)), toGizmo(center + Vector3(0.0f, halfSize, 0.0f)));
    batch.AddLine(toGizmo(center + Vector3(0.0f, 0.0f, -halfSize)), toGizmo(center + Vector3(0.0f, 0.0f, halfSize)));
}

void DrawDiamond3D(GizmoLineBatch& batch,
                   const auto& toGizmo,
                   const Vector3& center,
                   float r)
{
    const GizmoPoint xp = toGizmo(center + Vector3(r, 0.0f, 0.0f));
    const GizmoPoint xm = toGizmo(center + Vector3(-r, 0.0f, 0.0f));
    const GizmoPoint yp = toGizmo(center + Vector3(0.0f, r, 0.0f));
    const GizmoPoint ym = toGizmo(center + Vector3(0.0f, -r, 0.0f));
    const GizmoPoint zp = toGizmo(center + Vector3(0.0f, 0.0f, r));
    const GizmoPoint zm = toGizmo(center + Vector3(0.0f, 0.0f, -r));

    batch.AddLine(xp, zp);
    batch.AddLine(zp, xm);
    batch.AddLine(xm, zm);
    batch.AddLine(zm, xp);

    batch.AddLine(yp, xp);
    batch.AddLine(yp, xm);
    batch.AddLine(yp, zp);
    batch.AddLine(yp, zm);

    batch.AddLine(ym, xp);
    batch.AddLine(ym, xm);
    batch.AddLine(ym, zp);
    batch.AddLine(ym, zm);
}

bool ShouldDisplayConstraint(const Components::KimodoMotion& comp, float constraintTime, float currentTime)
{
    if (!comp.ShowOnlyCurrentConstraint)
        return true;
    const float fps = std::clamp(comp.ModelFps, 15.0f, 60.0f);
    const float tolerance = std::max(0.25f, 2.0f / fps);
    return std::fabs(constraintTime - currentTime) <= tolerance;
}

} // namespace

void DrawKimodoMotionGizmo(GizmoRenderContext& context,
                           const ECS::World& world,
                           ECS::EntityHandle entity)
{
    const auto* comp = world.GetComponent<Components::KimodoMotion>(entity);
    if (!comp || !comp->Enabled)
        return;

    Mathematics::WorldPosition worldPos{};
    Quaternion entityRot = Quaternion::Identity();
    float uniformScale = 1.0f;

    if (const auto* worldXf = world.GetComponent<Components::WorldTransform>(entity);
        worldXf && worldXf->HoldsPose(world.HasComponent<Components::Transform>(entity)))
    {
        worldPos = worldXf->Position;
        const glm::mat3& m = worldXf->Basis.GetGLM();
        const float sx = glm::length(m[0]);
        const float sy = glm::length(m[1]);
        const float sz = glm::length(m[2]);
        uniformScale = std::max(0.01f, (sx + sy + sz) / 3.0f);
        if (sx > 1e-5f && sy > 1e-5f && sz > 1e-5f)
        {
            const glm::mat3 rotMat(m[0] / sx, m[1] / sy, m[2] / sz);
            entityRot = Quaternion(glm::normalize(glm::quat_cast(rotMat)));
        }
        else if (const auto* xf = world.GetComponent<Components::Transform>(entity))
        {
            entityRot = xf->GetRotation().Normalized();
        }
    }
    else if (const auto* xf = world.GetComponent<Components::Transform>(entity))
    {
        worldPos = xf->Position;
        entityRot = xf->GetRotation().Normalized();
        const Vector3 s = xf->GetScale();
        uniformScale = std::max(0.01f, (std::abs(s.x) + std::abs(s.y) + std::abs(s.z)) / 3.0f);
    }
    else
    {
        return;
    }

    const KimodoMotionClip& clip = GetOrBuildClip(world, entity, *comp);
    if (clip.Trajectory.empty() || clip.Frames.empty())
        return;

    Animation::CanonicalHumanoidPose activePose;
    KimodoTrajectorySample activeRoot{};
    if (!SampleKimodoClip(clip, comp->PlaybackTime, comp->Looping, activePose, activeRoot))
        return;

    // Anchor the Stage-1 ground curve to the clip start origin even while ApplyRootMotion
    // translates the entity Transform along the active root sample.
    const Vector3 rootAnchor = comp->ApplyRootMotion
        ? Vector3(activeRoot.RootX, activeRoot.RootY, activeRoot.RootZ)
        : Vector3{};
    const Quaternion invActiveHeading = comp->ApplyRootMotion
        ? Quaternion::FromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), -activeRoot.HeadingRadians)
        : Quaternion::Identity();

    const GizmoPoint origin = context.ToDrawFrame(worldPos);
    const auto toGizmo = [&](const Vector3& clipLocal) -> GizmoPoint {
        const Vector3 rel = comp->ApplyRootMotion
            ? invActiveHeading.Rotate(clipLocal - rootAnchor)
            : clipLocal;
        return origin + entityRot.Rotate(rel * uniformScale);
    };

    const Vector3 basisX = entityRot.Rotate(invActiveHeading.Rotate(Vector3(1.0f, 0.0f, 0.0f))) * uniformScale;
    const Vector3 basisZ = entityRot.Rotate(invActiveHeading.Rotate(Vector3(0.0f, 0.0f, 1.0f))) * uniformScale;

    // 1. Live 3D Stage-1 root trajectory curve on the ground plane.
    {
        const Color kTrajectoryColor(0.24f, 0.84f, 0.96f, 0.95f);
        GizmoLineBatch batch(context, kTrajectoryColor, 2.0f);
        for (size_t i = 1u; i < clip.Trajectory.size(); ++i)
        {
            const KimodoTrajectorySample& a = clip.Trajectory[i - 1u];
            const KimodoTrajectorySample& b = clip.Trajectory[i];
            batch.AddLine(
                toGizmo(Vector3(a.RootX, a.RootY + kGroundLift, a.RootZ)),
                toGizmo(Vector3(b.RootX, b.RootY + kGroundLift, b.RootZ)));
        }

        // Start marker and initial facing direction arrow.
        const KimodoTrajectorySample& first = clip.Trajectory.front();
        const GizmoPoint startCenter = toGizmo(Vector3(first.RootX, first.RootY + kGroundLift, first.RootZ));
        DrawCircleInto(batch, startCenter, basisX, 0.14f, basisZ, 0.14f, 20);
        DrawHeadingArrow(batch, toGizmo, first.RootX, first.RootY + kGroundLift, first.RootZ, first.HeadingRadians, 0.42f);

        // Current root ground ring and active heading arrow.
        const GizmoPoint curCenter = toGizmo(Vector3(activeRoot.RootX, activeRoot.RootY + kGroundLift, activeRoot.RootZ));
        DrawCircleInto(batch, curCenter, basisX, 0.22f, basisZ, 0.22f, 24);
        DrawHeadingArrow(batch, toGizmo, activeRoot.RootX, activeRoot.RootY + kGroundLift, activeRoot.RootZ, activeRoot.HeadingRadians, 0.36f);
    }

    // 2. Authored constraints: 2D root waypoints, dense path knots, full-body keyframes, and end-effectors.
    const uint32 constraintCount = std::min(comp->ConstraintCount, kMaxKimodoConstraints);
    bool hasExplicitRootWaypoint = false;
    {
        const Color kWaypointColor(0.76f, 0.46f, 0.98f, 0.95f);
        const Color kDensePathColor(0.32f, 0.95f, 0.86f, 0.90f);
        const Color kFullBodyColor(0.95f, 0.64f, 0.24f, 0.92f);
        const Color kEndEffectorColor(0.98f, 0.36f, 0.56f, 0.96f);
        const Color kReachLineColor(0.98f, 0.62f, 0.72f, 0.75f);

        GizmoLineBatch waypointBatch(context, kWaypointColor, 1.8f);
        GizmoLineBatch denseBatch(context, kDensePathColor, 1.5f);
        GizmoLineBatch fullBodyBatch(context, kFullBodyColor, 1.8f);
        GizmoLineBatch effectorBatch(context, kEndEffectorColor, 2.0f);
        GizmoLineBatch reachBatch(context, kReachLineColor, 1.3f);

        for (uint32 i = 0u; i < constraintCount; ++i)
        {
            const KimodoStoredConstraint& c = comp->Constraints[i];
            if (c.Kind == KimodoConstraintKind::RootWaypoint2D || c.Kind == KimodoConstraintKind::DensePath2D)
                hasExplicitRootWaypoint = true;

            if (!ShouldDisplayConstraint(*comp, c.TimeSeconds, activeRoot.TimeSeconds))
                continue;

            if (c.Kind == KimodoConstraintKind::RootWaypoint2D || c.Kind == KimodoConstraintKind::DensePath2D)
            {
                GizmoLineBatch& b = (c.Kind == KimodoConstraintKind::DensePath2D) ? denseBatch : waypointBatch;
                const GizmoPoint ringCenter = toGizmo(Vector3(c.PosX, kGroundLift + 0.005f, c.PosZ));
                DrawCircleInto(b, ringCenter, basisX, 0.18f, basisZ, 0.18f, 20);
                b.AddLine(toGizmo(Vector3(c.PosX, kGroundLift, c.PosZ)),
                          toGizmo(Vector3(c.PosX, 0.34f, c.PosZ)));
                if (c.HasHeading != 0u)
                {
                    DrawHeadingArrow(b, toGizmo, c.PosX, kGroundLift + 0.01f, c.PosZ, c.HeadingDeg * kDegToRad, 0.38f);
                }
            }
            else if (c.Kind == KimodoConstraintKind::FullBodyKeyframe)
            {
                const GizmoPoint center = toGizmo(Vector3(c.PosX, kGroundLift + 0.01f, c.PosZ));
                DrawCircleInto(fullBodyBatch, center, basisX, 0.28f, basisZ, 0.28f, 4);
                fullBodyBatch.AddLine(
                    toGizmo(Vector3(c.PosX, kGroundLift, c.PosZ)),
                    toGizmo(Vector3(c.PosX, 1.05f, c.PosZ)));
                DrawHeadingArrow(fullBodyBatch, toGizmo, c.PosX, 0.55f, c.PosZ, c.HeadingDeg * kDegToRad, 0.35f);
            }
            else if (c.Kind == KimodoConstraintKind::EndEffector)
            {
                const Vector3 targetPos(c.PosX, c.PosY, c.PosZ);
                DrawCrosshair3D(effectorBatch, toGizmo, targetPos, 0.10f);
                DrawDiamond3D(effectorBatch, toGizmo, targetPos, 0.07f);

                const Animation::HumanBone bone = EffectorSlotToHumanBone(c.Effector);
                const Vector3 actualPos = ComputeCanonicalBoneWorldPosition(activePose, comp->SkeletonKind, bone);
                reachBatch.AddLine(toGizmo(actualPos), toGizmo(targetPos));
            }
        }

        // Fallback quick waypoint endpoint marker when no explicit waypoints exist.
        if (!hasExplicitRootWaypoint &&
            (std::fabs(comp->WaypointEndX) > 1e-3f || std::fabs(comp->WaypointEndZ) > 1e-3f) &&
            ShouldDisplayConstraint(*comp, clip.DurationSeconds, activeRoot.TimeSeconds))
        {
            const GizmoPoint endCenter = toGizmo(Vector3(comp->WaypointEndX, kGroundLift + 0.005f, comp->WaypointEndZ));
            DrawCircleInto(waypointBatch, endCenter, basisX, 0.18f, basisZ, 0.18f, 20);
            waypointBatch.AddLine(
                toGizmo(Vector3(comp->WaypointEndX, kGroundLift, comp->WaypointEndZ)),
                toGizmo(Vector3(comp->WaypointEndX, 0.36f, comp->WaypointEndZ)));
        }

        // Fallback quick hand IK target crosshair & reach line.
        if (comp->UseHandConstraint &&
            ShouldDisplayConstraint(*comp, clip.DurationSeconds * 0.5f, activeRoot.TimeSeconds))
        {
            const Vector3 targetPos(comp->HandTargetX, comp->HandTargetY, comp->HandTargetZ);
            DrawCrosshair3D(effectorBatch, toGizmo, targetPos, 0.10f);
            DrawDiamond3D(effectorBatch, toGizmo, targetPos, 0.07f);
            const Vector3 handPos =
                ComputeCanonicalBoneWorldPosition(activePose, comp->SkeletonKind, Animation::HumanBone::RightHand);
            reachBatch.AddLine(toGizmo(handPos), toGizmo(targetPos));
        }
    }

    // 3. Foot contact lock rings (green = locked stance, amber = swing phase).
    if (comp->ShowFootContacts)
    {
        const Color kLockedColor(0.20f, 0.90f, 0.44f, 0.95f);
        const Color kSwingColor(0.96f, 0.68f, 0.16f, 0.88f);

        const Vector3 leftFoot =
            ComputeCanonicalBoneWorldPosition(activePose, comp->SkeletonKind, Animation::HumanBone::LeftFoot);
        const Vector3 rightFoot =
            ComputeCanonicalBoneWorldPosition(activePose, comp->SkeletonKind, Animation::HumanBone::RightFoot);

        auto drawFootRing = [&](const Vector3& footPos, bool locked) {
            GizmoLineBatch batch(context, locked ? kLockedColor : kSwingColor, locked ? 2.2f : 1.5f);
            const GizmoPoint groundPt = toGizmo(Vector3(footPos.x, kFootRingLift, footPos.z));
            DrawCircleInto(batch, groundPt, basisX, 0.12f, basisZ, 0.12f, 20);
            if (locked)
            {
                DrawCircleInto(batch, groundPt, basisX, 0.07f, basisZ, 0.07f, 16);
                batch.AddLine(groundPt, toGizmo(footPos));
            }
        };

        drawFootRing(leftFoot, activeRoot.LeftFootContact);
        drawFootRing(rightFoot, activeRoot.RightFootContact);
    }

    // 4. Full SOMA-77 / SOMA-30 Core / G1-34 skeleton stick rig.
    if (comp->ShowSkeleton)
    {
        std::vector<Vector3> jointPositions;
        std::vector<int32> jointParents;
        ComputeCanonicalSkeletonJoints(activePose, comp->SkeletonKind, comp->Core30Only, jointPositions, jointParents);

        const Color kBoneColor(0.92f, 0.96f, 1.0f, 0.92f);
        const Color kJointTickColor(0.32f, 0.78f, 0.98f, 0.95f);
        GizmoLineBatch boneBatch(context, kBoneColor, 1.7f);
        GizmoLineBatch jointBatch(context, kJointTickColor, 1.4f);

        for (size_t i = 0u; i < jointPositions.size(); ++i)
        {
            const int32 parent = jointParents[i];
            if (parent >= 0 && static_cast<size_t>(parent) < jointPositions.size())
                boneBatch.AddLine(toGizmo(jointPositions[static_cast<size_t>(parent)]), toGizmo(jointPositions[i]));
            DrawCrosshair3D(jointBatch, toGizmo, jointPositions[i], 0.022f);
        }
    }
}

} // namespace GameEngine::KimodoMotion
