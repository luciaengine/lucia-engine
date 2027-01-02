#include "NekoAnimatorGizmo.h"

#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "NekoAnimator.h"
#include "NekoAnimatorComponent.h"
#include "NekoAnimatorRuntimeBridge.h"
#include "SceneView/SceneViewGizmos.h"
#include "Types/Color.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace GameEngine::NekoAnimator
{
namespace
{

using Editor::SceneTools::GizmoLineBatch;
using Editor::SceneTools::GizmoPoint;
using Editor::SceneTools::GizmoRenderContext;
using Mathematics::Quaternion;
using Mathematics::Vector3;
using Mathematics::WorldPosition;

constexpr float kSkeletonLineThickness = 1.6f;
constexpr float kSelectedSphereRadius = 0.055f;
constexpr float kIkRingRadius = 0.065f;
constexpr float kPinDiamondRadius = 0.055f;
constexpr float kSpringRingRadius = 0.042f;

GizmoPoint ToPoint(const GizmoRenderContext& ctx, const Vector3& worldPos)
{
    return ctx.ToDrawFrame(WorldPosition::FromVector3(worldPos));
}

void DrawDiamond(GizmoLineBatch& batch, const GizmoPoint& center, float r)
{
    const GizmoPoint px = center + Vector3(r, 0.0f, 0.0f);
    const GizmoPoint nx = center + Vector3(-r, 0.0f, 0.0f);
    const GizmoPoint py = center + Vector3(0.0f, r, 0.0f);
    const GizmoPoint ny = center + Vector3(0.0f, -r, 0.0f);
    const GizmoPoint pz = center + Vector3(0.0f, 0.0f, r);
    const GizmoPoint nz = center + Vector3(0.0f, 0.0f, -r);

    batch.AddLine(py, px);
    batch.AddLine(py, nx);
    batch.AddLine(py, pz);
    batch.AddLine(py, nz);
    batch.AddLine(ny, px);
    batch.AddLine(ny, nx);
    batch.AddLine(ny, pz);
    batch.AddLine(ny, nz);
    batch.AddLine(px, pz);
    batch.AddLine(pz, nx);
    batch.AddLine(nx, nz);
    batch.AddLine(nz, px);
}

void BuildFallbackRestSnapshot(const ECS::World& world,
                               ECS::EntityHandle entity,
                               const Components::NekoAnimator& comp,
                               NekoGizmoSnapshot& outSnap)
{
    Vector3 rootPos(0.0f, 0.0f, 0.0f);
    Quaternion rootRot = Quaternion::Identity();
    if (const auto* wxf = world.GetComponent<Components::WorldTransform>(entity);
        wxf && wxf->HoldsPose(world.HasComponent<Components::Transform>(entity)))
    {
        rootPos = Vector3(static_cast<float>(wxf->Position.X),
                          static_cast<float>(wxf->Position.Y),
                          static_cast<float>(wxf->Position.Z));
        const glm::mat3& m = wxf->Basis.GetGLM();
        const float sx = glm::length(m[0]);
        const float sy = glm::length(m[1]);
        const float sz = glm::length(m[2]);
        if (sx > 1e-5f && sy > 1e-5f && sz > 1e-5f)
            rootRot = Quaternion(glm::normalize(glm::quat_cast(glm::mat3(m[0] / sx, m[1] / sy, m[2] / sz))));
    }
    else if (const auto* xf = world.GetComponent<Components::Transform>(entity))
    {
        rootPos = Vector3(static_cast<float>(xf->Position.X),
                          static_cast<float>(xf->Position.Y),
                          static_cast<float>(xf->Position.Z));
        rootRot = xf->GetRotation().Normalized();
    }

    const auto& table = GetNekoBoneTable();
    outSnap = NekoGizmoSnapshot{};
    outSnap.BoneCount = static_cast<std::uint32_t>(table.size());
    outSnap.BoneCanonicalIndex.fill(-1);
    std::array<Vector3, kNekoCanonicalBoneCount> localWorld{};
    for (std::size_t i = 0; i < table.size(); ++i)
    {
        const int p = table[i].ParentIndex;
        localWorld[i] = (p >= 0) ? (localWorld[static_cast<std::size_t>(p)] + table[i].RestOffset) : table[i].RestOffset;
        outSnap.BoneWorldPos[i] = rootPos + rootRot.Rotate(localWorld[i]);
        outSnap.BoneParent[i] = p;
        outSnap.BoneCanonicalIndex[i] = static_cast<std::int16_t>(i);
    }

    const std::array<int, 4> endCanon = {9, 13, 16, 20};
    const std::array<bool, 4> ikOn = {comp.IkLeftHand, comp.IkRightHand, comp.IkLeftFoot, comp.IkRightFoot};
    const std::array<bool, 4> pinned = {comp.PinLeftHand, comp.PinRightHand, comp.PinLeftFoot, comp.PinRightFoot};
    const std::array<bool, 4> lockRot = {
        comp.PinLockRotLeftHand, comp.PinLockRotRightHand, comp.PinLockRotLeftFoot, comp.PinLockRotRightFoot};
    for (std::size_t li = 0; li < 4u; ++li)
    {
        const auto idx = static_cast<std::size_t>(endCanon[li]);
        outSnap.LimbEndWorldPos[li] = outSnap.BoneWorldPos[idx];
        outSnap.LimbPinWorldAnchor[li] = outSnap.BoneWorldPos[idx];
        outSnap.LimbTargetWorldPos[li] = outSnap.BoneWorldPos[idx];
        outSnap.LimbIkEnabled[li] = ikOn[li];
        outSnap.LimbPinned[li] = pinned[li];
        outSnap.LimbPinLockRot[li] = lockRot[li];
    }

    outSnap.SelectedCanonicalBone = std::clamp(
        static_cast<int>(comp.SelectedBoneIndex), 0, static_cast<int>(kNekoCanonicalBoneCount) - 1);
    outSnap.HasSelectedWorldPos = true;
    outSnap.SelectedBoneWorldPos = outSnap.BoneWorldPos[static_cast<std::size_t>(outSnap.SelectedCanonicalBone)];
    outSnap.SelectedBoneWorldRot = rootRot;
}

} // namespace

void DrawNekoAnimatorGizmo(GizmoRenderContext& context,
                           const ECS::World& world,
                           ECS::EntityHandle entity)
{
    const auto* comp = world.GetComponent<Components::NekoAnimator>(entity);
    if (!comp || !comp->Enabled)
        return;

    NekoGizmoSnapshot snap{};
    bool hasSnapshot = false;
    if (const auto* api = ResolveNekoRuntimeApi(&world, entity); api && api->GetGizmoSnapshot)
        hasSnapshot = api->GetGizmoSnapshot(world.GetWorldId(), entity, &snap) && snap.BoneCount > 0u;

    if (!hasSnapshot)
        BuildFallbackRestSnapshot(world, entity, *comp, snap);

    if (snap.BoneCount == 0u)
        return;

    const bool showSkeleton = (comp->DisplayFlags & Components::kNekoDisplaySkeleton) != 0u;
    const bool showBones = (comp->DisplayFlags & Components::kNekoDisplayBones) != 0u;
    const bool showGhosts = (comp->DisplayFlags & Components::kNekoDisplayGhosts) != 0u;
    const bool showTrail = (comp->DisplayFlags & Components::kNekoDisplayTrail) != 0u;

    // 1. Live 3D skeleton bone hierarchy lines.
    if (showSkeleton)
    {
        const Color kBoneColor(0.32f, 0.84f, 0.96f, 0.90f);
        GizmoLineBatch batch(context, kBoneColor, kSkeletonLineThickness);
        for (std::uint32_t i = 0; i < snap.BoneCount; ++i)
        {
            const std::int32_t p = snap.BoneParent[i];
            if (p >= 0 && static_cast<std::uint32_t>(p) < snap.BoneCount)
            {
                batch.AddLine(ToPoint(context, snap.BoneWorldPos[static_cast<std::uint32_t>(p)]),
                              ToPoint(context, snap.BoneWorldPos[i]));
            }
        }
    }

    // 1b. Ghost silhouettes (onion-skin offsets along entity travel/heading) when enabled.
    if (showGhosts)
    {
        const std::array<std::pair<Vector3, Color>, 2> ghosts = {{
            {Vector3(-0.22f, 0.0f, -0.18f), Color(0.95f, 0.50f, 0.72f, 0.34f)},
            {Vector3( 0.22f, 0.0f,  0.18f), Color(0.45f, 0.80f, 0.98f, 0.34f)},
        }};
        for (const auto& [offset, color] : ghosts)
        {
            GizmoLineBatch ghostBatch(context, color, 1.1f);
            for (std::uint32_t i = 0; i < snap.BoneCount; ++i)
            {
                const std::int32_t p = snap.BoneParent[i];
                if (p >= 0 && static_cast<std::uint32_t>(p) < snap.BoneCount)
                {
                    ghostBatch.AddLine(ToPoint(context, snap.BoneWorldPos[static_cast<std::uint32_t>(p)] + offset),
                                       ToPoint(context, snap.BoneWorldPos[i] + offset));
                }
            }
        }
    }

    // 1c. Limb motion trail arcs (compact per-entity ring history sampled during draw).
    if (showTrail)
    {
        constexpr std::size_t kTrailSamples = 18u;
        struct TrailHistory
        {
            std::array<std::array<Vector3, kTrailSamples>, 4> Points{};
            std::size_t Count = 0u;
            std::size_t Head = 0u;
        };
        static TrailHistory s_Trail;
        const bool moved = (s_Trail.Count == 0u) ||
            ((snap.LimbEndWorldPos[0] - s_Trail.Points[0][(s_Trail.Head + kTrailSamples - 1u) % kTrailSamples]).LengthSquared() > 1e-5f) ||
            ((snap.LimbEndWorldPos[1] - s_Trail.Points[1][(s_Trail.Head + kTrailSamples - 1u) % kTrailSamples]).LengthSquared() > 1e-5f);
        if (moved)
        {
            for (std::size_t li = 0; li < 4u; ++li)
                s_Trail.Points[li][s_Trail.Head] = snap.LimbEndWorldPos[li];
            s_Trail.Head = (s_Trail.Head + 1u) % kTrailSamples;
            s_Trail.Count = std::min(s_Trail.Count + 1u, kTrailSamples);
        }
        const std::array<Color, 4> trailColors = {{
            Color(0.28f, 0.85f, 0.98f, 0.70f),
            Color(0.98f, 0.72f, 0.28f, 0.70f),
            Color(0.28f, 0.85f, 0.98f, 0.55f),
            Color(0.98f, 0.72f, 0.28f, 0.55f),
        }};
        if (s_Trail.Count >= 2u)
        {
            for (std::size_t li = 0; li < 4u; ++li)
            {
                GizmoLineBatch tb(context, trailColors[li], 1.4f);
                const std::size_t start = (s_Trail.Head + kTrailSamples - s_Trail.Count) % kTrailSamples;
                for (std::size_t k = 1u; k < s_Trail.Count; ++k)
                {
                    const std::size_t a = (start + k - 1u) % kTrailSamples;
                    const std::size_t b = (start + k) % kTrailSamples;
                    tb.AddLine(ToPoint(context, s_Trail.Points[li][a]), ToPoint(context, s_Trail.Points[li][b]));
                }
            }
        }
    }

    // 2. Highlighted selected bone wire sphere and local XYZ axes.
    if (showBones && snap.HasSelectedWorldPos)
    {
        const GizmoPoint selCenter = ToPoint(context, snap.SelectedBoneWorldPos);
        const Color kSelectedColor(1.0f, 0.82f, 0.22f, 0.98f);
        context.DrawWireSphere(selCenter, kSelectedSphereRadius, kSelectedColor, 2.0f);

        constexpr float kAxisLen = 0.09f;
        const Vector3 axX = snap.SelectedBoneWorldRot.Rotate(Vector3(kAxisLen, 0.0f, 0.0f));
        const Vector3 axY = snap.SelectedBoneWorldRot.Rotate(Vector3(0.0f, kAxisLen, 0.0f));
        const Vector3 axZ = snap.SelectedBoneWorldRot.Rotate(Vector3(0.0f, 0.0f, kAxisLen));
        context.DrawColoredLine(selCenter, selCenter + axX, Color(0.95f, 0.28f, 0.28f, 0.95f), 1.8f);
        context.DrawColoredLine(selCenter, selCenter + axY, Color(0.28f, 0.92f, 0.42f, 0.95f), 1.8f);
        context.DrawColoredLine(selCenter, selCenter + axZ, Color(0.28f, 0.62f, 0.98f, 0.95f), 1.8f);
    }

    // 3. IK end-effector rings and world-space spatial Pin diamond/box markers.
    const Color kIkRingColor(0.36f, 0.92f, 0.68f, 0.95f);
    const Color kPinReachedColor(0.20f, 0.95f, 0.78f, 0.98f);
    const Color kPinMissedColor(0.98f, 0.28f, 0.28f, 0.98f);

    for (std::size_t li = 0; li < 4u; ++li)
    {
        const GizmoPoint endPt = ToPoint(context, snap.LimbEndWorldPos[li]);
        if (snap.LimbIkEnabled[li])
        {
            context.DrawWireCircle(endPt, Vector3(0.0f, 1.0f, 0.0f), kIkRingRadius, kIkRingColor, 1.8f);
            context.DrawWireCircle(endPt, Vector3(0.0f, 0.0f, 1.0f), kIkRingRadius * 0.72f, kIkRingColor, 1.2f);
        }

        if (snap.LimbPinned[li])
        {
            const GizmoPoint anchorPt = ToPoint(context, snap.LimbPinWorldAnchor[li]);
            const Color pinColor = snap.LimbMissed[li] ? kPinMissedColor : kPinReachedColor;

            context.DrawWireBox(anchorPt, Vector3(0.042f, 0.042f, 0.042f), pinColor, 1.8f);
            {
                GizmoLineBatch diamond(context, pinColor, 1.8f);
                DrawDiamond(diamond, anchorPt, kPinDiamondRadius);
                if (snap.LimbMissed[li] || (snap.LimbPinWorldAnchor[li] - snap.LimbEndWorldPos[li]).LengthSquared() > 1e-4f)
                    diamond.AddLine(endPt, anchorPt);
            }
            if (snap.LimbPinLockRot[li])
                context.DrawWireCircle(anchorPt, Vector3(0.0f, 1.0f, 0.0f), kPinDiamondRadius * 1.35f, pinColor, 1.4f);
        }
    }

    // 4. Optional custom bone IK chain marker.
    if (snap.CustomIkEnabled && snap.CustomIkCanonicalBone >= 0)
    {
        const Color kCustomIkColor(0.98f, 0.68f, 0.25f, 0.96f);
        const GizmoPoint endPt = ToPoint(context, snap.CustomIkEndWorldPos);
        context.DrawWireCircle(endPt, Vector3(0.0f, 1.0f, 0.0f), kIkRingRadius * 1.15f, kCustomIkColor, 2.0f);
    }

    // 5. Spring chain indicators on spring-driven canonical bones.
    if (snap.SpringCanonicalMask != 0u)
    {
        const Color kSpringColor(0.88f, 0.45f, 0.98f, 0.95f);
        GizmoLineBatch springBatch(context, kSpringColor, 1.6f);
        for (std::uint32_t i = 0; i < snap.BoneCount; ++i)
        {
            const std::int16_t canon = snap.BoneCanonicalIndex[i];
            if (canon < 0 || (snap.SpringCanonicalMask & (1u << static_cast<std::uint32_t>(canon))) == 0u)
                continue;

            const GizmoPoint bonePt = ToPoint(context, snap.BoneWorldPos[i]);
            context.DrawWireCircle(bonePt, Vector3(0.0f, 1.0f, 0.0f), kSpringRingRadius, kSpringColor, 1.6f);
            const std::int32_t p = snap.BoneParent[i];
            if (p >= 0 && static_cast<std::uint32_t>(p) < snap.BoneCount)
            {
                const Vector3 a = snap.BoneWorldPos[static_cast<std::uint32_t>(p)];
                const Vector3 b = snap.BoneWorldPos[i];
                const Vector3 seg = b - a;
                const Vector3 side = Vector3::Cross(seg, Vector3(0.0f, 0.0f, 1.0f)).NormalizeOr(Vector3(1.0f, 0.0f, 0.0f)) * 0.025f;
                Vector3 prev = a;
                constexpr int kCoils = 4;
                for (int c = 1; c <= kCoils; ++c)
                {
                    const float t = static_cast<float>(c) / static_cast<float>(kCoils);
                    const float sign = (c % 2 == 0) ? 1.0f : -1.0f;
                    const Vector3 next = (c == kCoils) ? b : (a + seg * t + side * sign);
                    springBatch.AddLine(ToPoint(context, prev), ToPoint(context, next));
                    prev = next;
                }
            }
        }
    }
}

} // namespace GameEngine::NekoAnimator
