#include "CrayonHumansGizmo.h"

#include "Animation/HumanBone.h"
#include "Animation/Humanoid/CanonicalHumanoidPose.h"
#include "Animation/Skeleton/SkeletonData.h"
#include "Components/Animation/SkeletonRef.h"
#include "Components/HierarchyQueries.h"
#include "Components/Transform.h"
#include "CrayonCharacterComponent.h"
#include "CrayonCharacterPreset.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "ECSModules/Rendering/SkeletonStore.h"
#include "Mathematics/Angle.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "SceneView/SceneViewGizmos.h"
#include "Types/Color.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace GameEngine::CrayonHumans
{
namespace
{

using Animation::HumanBone;
using Editor::SceneTools::GizmoDepthMode;
using Editor::SceneTools::GizmoDepthModeScope;
using Editor::SceneTools::GizmoLineBatch;
using Editor::SceneTools::GizmoPoint;
using Editor::SceneTools::GizmoRenderContext;
using Mathematics::Quaternion;
using Mathematics::Vector3;

constexpr float kReferenceHeightMeters = 1.68f;
constexpr float kRulerThickness = 1.5f;
constexpr float kRingThickness = 1.3f;
constexpr float kSkeletonThickness = 2.0f;
constexpr float kWindThickness = 1.8f;

struct EntityFrame
{
    Mathematics::WorldPosition Position{};
    Quaternion Rotation = Quaternion::Identity();
    float Scale = 1.0f;
    bool Valid = false;
};

EntityFrame ResolveEntityFrame(const ECS::World& world, ECS::EntityHandle entity)
{
    EntityFrame frame{};
    if (const auto* worldXf = world.GetComponent<Components::WorldTransform>(entity);
        worldXf && worldXf->HoldsPose(world.HasComponent<Components::Transform>(entity)))
    {
        frame.Position = worldXf->Position;
        const glm::mat3& m = worldXf->Basis.GetGLM();
        const float sx = glm::length(m[0]);
        const float sy = glm::length(m[1]);
        const float sz = glm::length(m[2]);
        frame.Scale = std::max(0.01f, (sx + sy + sz) / 3.0f);
        if (sx > 1e-5f && sy > 1e-5f && sz > 1e-5f)
        {
            const glm::mat3 rotMat(m[0] / sx, m[1] / sy, m[2] / sz);
            frame.Rotation = Quaternion(glm::normalize(glm::quat_cast(rotMat)));
        }
        else if (const auto* xf = world.GetComponent<Components::Transform>(entity))
        {
            frame.Rotation = xf->GetRotation().Normalized();
        }
        frame.Valid = true;
        return frame;
    }

    if (const auto* xf = world.GetComponent<Components::Transform>(entity))
    {
        frame.Position = xf->Position;
        frame.Rotation = xf->GetRotation().Normalized();
        const Vector3 s = xf->GetScale();
        frame.Scale = std::max(0.01f, (std::abs(s.x) + std::abs(s.y) + std::abs(s.z)) / 3.0f);
        frame.Valid = true;
    }
    return frame;
}

bool TryDrawLiveSkeletonOverlay(GizmoRenderContext& context,
                                const ECS::World& world,
                                ECS::EntityHandle rootEntity,
                                const GizmoPoint& origin,
                                const Quaternion& rot,
                                float entityScale)
{
    auto& skStore = Engine::Renderer::SkeletonStore::Instance();

    auto findSkeletonRef = [&]() -> const Components::SkeletonRef* {
        if (const auto* direct = world.GetComponent<Components::SkeletonRef>(rootEntity);
            direct && direct->skeletonId != 0u && direct->runtimeId != 0u)
        {
            return direct;
        }
        if (ECS::World* mutableWorld = context.GetWorld())
        {
            std::vector<ECS::EntityHandle> children;
            Components::ChildrenOf(*mutableWorld, rootEntity, children);
            for (ECS::EntityHandle child : children)
            {
                if (const auto* childRef = mutableWorld->GetComponent<Components::SkeletonRef>(child);
                    childRef && childRef->skeletonId != 0u && childRef->runtimeId != 0u)
                {
                    return childRef;
                }
            }
        }
        return nullptr;
    };

    const Components::SkeletonRef* sref = findSkeletonRef();
    if (!sref)
        return false;

    const Animation::SkeletonData* skel = skStore.Get(sref->skeletonId);
    const auto* runtime = skStore.GetRuntime(sref->runtimeId);
    if (!skel || !runtime || skel->BoneCount == 0u)
        return false;
    if (runtime->CompactSkinMatrices.size() < static_cast<std::size_t>(skel->BoneCount) * 16u ||
        skel->InverseBind.size() < static_cast<std::size_t>(skel->BoneCount) * 16u ||
        skel->Parent.size() < skel->BoneCount)
    {
        return false;
    }

    std::vector<GizmoPoint> jointPositions;
    jointPositions.reserve(skel->BoneCount);
    for (std::uint32_t i = 0u; i < skel->BoneCount; ++i)
    {
        const float* inv = skel->InverseBind.data() + static_cast<std::size_t>(i) * 16u;
        const float rx = -inv[12];
        const float ry = -inv[13];
        const float rz = -inv[14];
        const float* m = runtime->CompactSkinMatrices.data() + static_cast<std::size_t>(i) * 16u;
        const Vector3 local(
            (m[0] * rx + m[4] * ry + m[8] * rz + m[12]) * entityScale,
            (m[1] * rx + m[5] * ry + m[9] * rz + m[13]) * entityScale,
            (m[2] * rx + m[6] * ry + m[10] * rz + m[14]) * entityScale);
        jointPositions.push_back(origin + rot.Rotate(local));
    }

    GizmoDepthModeScope depthScope(context, GizmoDepthMode::AlwaysOnTop);
    const Color kBoneColor(0.98f, 0.78f, 0.24f, 0.96f);
    GizmoLineBatch bones(context, kBoneColor, kSkeletonThickness);
    for (std::uint32_t i = 0u; i < skel->BoneCount; ++i)
    {
        const std::int32_t parentIdx = skel->Parent[i];
        if (parentIdx >= 0 && static_cast<std::uint32_t>(parentIdx) < skel->BoneCount)
            bones.AddLine(jointPositions[static_cast<std::size_t>(parentIdx)], jointPositions[i]);
    }
    return true;
}

void DrawProceduralSkeletonOverlay(GizmoRenderContext& context,
                                   const Components::CrayonCharacter& comp,
                                   const CrayonBodySculptParams& sculpt,
                                   const GizmoPoint& origin,
                                   const Quaternion& rot,
                                   float heightMeters)
{
    const float hScale = heightMeters / kReferenceHeightMeters;
    const Vector3 hipScale = sculpt.ComputeBoneScale(HumanBone::Hips);
    const Vector3 chestScale = sculpt.ComputeBoneScale(HumanBone::Chest);
    const Vector3 armScale = sculpt.ComputeBoneScale(HumanBone::LeftUpperArm);
    const Vector3 legScale = sculpt.ComputeBoneScale(HumanBone::LeftUpperLeg);

    auto pt = [&](float x, float y, float z) -> GizmoPoint {
        return origin + rot.Rotate(Vector3(x * hScale, y * hScale, z * hScale));
    };

    const float hipY = 0.96f * legScale.y;
    const float spineY = hipY + 0.14f;
    const float chestY = spineY + 0.22f;
    const float neckY = chestY + 0.18f * sculpt.NeckLength;
    const float headY = neckY + 0.14f * sculpt.HeadScale;
    const float shX = 0.19f * chestScale.x;
    const float armDrop = (comp.TargetRestPose == 0u) ? 0.16f : 0.0f;
    const float elbowX = shX + 0.27f * armScale.x;
    const float handX = elbowX + 0.26f * armScale.x;
    const float hipX = 0.10f * hipScale.x;
    const float kneeY = hipY * 0.52f;

    const GizmoPoint pHips = pt(0.0f, hipY, 0.0f);
    const GizmoPoint pSpine = pt(0.0f, spineY, 0.0f);
    const GizmoPoint pChest = pt(0.0f, chestY, 0.0f);
    const GizmoPoint pNeck = pt(0.0f, neckY, 0.0f);
    const GizmoPoint pHead = pt(0.0f, headY, 0.0f);

    const GizmoPoint pLSh = pt(shX, chestY + 0.08f, 0.0f);
    const GizmoPoint pLElb = pt(elbowX, chestY + 0.08f - armDrop, 0.0f);
    const GizmoPoint pLHnd = pt(handX, chestY + 0.08f - armDrop * 2.0f, 0.0f);

    const GizmoPoint pRSh = pt(-shX, chestY + 0.08f, 0.0f);
    const GizmoPoint pRElb = pt(-elbowX, chestY + 0.08f - armDrop, 0.0f);
    const GizmoPoint pRHnd = pt(-handX, chestY + 0.08f - armDrop * 2.0f, 0.0f);

    const GizmoPoint pLHip = pt(hipX, hipY, 0.0f);
    const GizmoPoint pLKnee = pt(hipX, kneeY, 0.0f);
    const GizmoPoint pLFoot = pt(hipX, 0.06f, 0.0f);
    const GizmoPoint pLToe = pt(hipX, 0.02f, 0.11f * sculpt.HandFootScale);

    const GizmoPoint pRHip = pt(-hipX, hipY, 0.0f);
    const GizmoPoint pRKnee = pt(-hipX, kneeY, 0.0f);
    const GizmoPoint pRFoot = pt(-hipX, 0.06f, 0.0f);
    const GizmoPoint pRToe = pt(-hipX, 0.02f, 0.11f * sculpt.HandFootScale);

    GizmoDepthModeScope depthScope(context, GizmoDepthMode::AlwaysOnTop);
    const Color kBoneColor(0.98f, 0.78f, 0.24f, 0.96f);
    GizmoLineBatch bones(context, kBoneColor, kSkeletonThickness);
    bones.AddLine(pHips, pSpine);
    bones.AddLine(pSpine, pChest);
    bones.AddLine(pChest, pNeck);
    bones.AddLine(pNeck, pHead);

    bones.AddLine(pChest, pLSh);
    bones.AddLine(pLSh, pLElb);
    bones.AddLine(pLElb, pLHnd);

    bones.AddLine(pChest, pRSh);
    bones.AddLine(pRSh, pRElb);
    bones.AddLine(pRElb, pRHnd);

    bones.AddLine(pHips, pLHip);
    bones.AddLine(pLHip, pLKnee);
    bones.AddLine(pLKnee, pLFoot);
    bones.AddLine(pLFoot, pLToe);

    bones.AddLine(pHips, pRHip);
    bones.AddLine(pRHip, pRKnee);
    bones.AddLine(pRKnee, pRFoot);
    bones.AddLine(pRFoot, pRToe);
}

} // namespace

void DrawCrayonCharacterGizmo(GizmoRenderContext& context,
                              const ECS::World& world,
                              ECS::EntityHandle entity)
{
    const auto* comp = world.GetComponent<Components::CrayonCharacter>(entity);
    if (!comp || !comp->Enabled)
        return;

    const EntityFrame frame = ResolveEntityFrame(world, entity);
    if (!frame.Valid)
        return;

    const CrayonBodySculptParams sculpt = ExtractCrayonSculptParams(*comp);
    const float heightMeters = sculpt.HeightMeters;
    const float hScale = heightMeters / kReferenceHeightMeters;

    const GizmoPoint origin = context.ToDrawFrame(frame.Position);
    const Vector3 axisX = frame.Rotation.Rotate(Vector3(1.0f, 0.0f, 0.0f));
    const Vector3 axisY = frame.Rotation.Rotate(Vector3(0.0f, 1.0f, 0.0f));
    const Vector3 axisZ = frame.Rotation.Rotate(Vector3(0.0f, 0.0f, 1.0f));

    const auto toWorld = [&](float lx, float ly, float lz) -> GizmoPoint {
        return origin + axisX * lx + axisY * ly + axisZ * lz;
    };

    const Vector3 chestScale = sculpt.ComputeBoneScale(HumanBone::Chest);
    const Vector3 waistScale = sculpt.ComputeBoneScale(HumanBone::Spine);
    const Vector3 hipScale = sculpt.ComputeBoneScale(HumanBone::Hips);
    const Vector3 headScale = sculpt.ComputeBoneScale(HumanBone::Head);

    // 1. Live 3D Height Ruler and vertical 0.10m / 0.50m scale ticks.
    {
        const float rulerX = -(0.56f * std::max(1.0f, chestScale.x)) * hScale;
        const Color kRulerColor(0.36f, 0.80f, 0.96f, 0.90f);
        GizmoLineBatch ruler(context, kRulerColor, kRulerThickness);

        ruler.AddLine(toWorld(rulerX, 0.0f, 0.0f), toWorld(rulerX, heightMeters, 0.0f));
        // Bottom and top horizontal measurement brackets toward character center.
        ruler.AddLine(toWorld(rulerX - 0.06f, 0.0f, 0.0f), toWorld(rulerX + 0.16f, 0.0f, 0.0f));
        ruler.AddLine(toWorld(rulerX - 0.06f, heightMeters, 0.0f), toWorld(rulerX + 0.16f, heightMeters, 0.0f));

        const int decimeterSteps = static_cast<int>(std::floor(heightMeters * 10.0f));
        for (int dm = 1; dm <= decimeterSteps; ++dm)
        {
            const float y = static_cast<float>(dm) * 0.10f;
            if (heightMeters - y < 0.03f)
                continue;
            const bool isMajor = (dm % 5) == 0;
            const float tickLen = isMajor ? 0.10f : 0.045f;
            ruler.AddLine(toWorld(rulerX, y, 0.0f), toWorld(rulerX + tickLen, y, 0.0f));
        }
    }

    // 2. Shoulder, Chest, Waist, Hip, and Crown proportion measurement rings.
    {
        const Color kRingColor(0.95f, 0.78f, 0.36f, 0.78f);
        GizmoLineBatch rings(context, kRingColor, kRingThickness);

        // Shoulder ring
        Editor::SceneTools::DrawCircleInto(
            rings,
            toWorld(0.0f, heightMeters * 0.84f, 0.0f),
            axisX, 0.24f * chestScale.x * hScale,
            axisZ, 0.13f * chestScale.z * hScale,
            28);

        // Chest ring
        Editor::SceneTools::DrawCircleInto(
            rings,
            toWorld(0.0f, heightMeters * 0.74f, 0.0f),
            axisX, 0.20f * chestScale.x * hScale,
            axisZ, 0.145f * chestScale.z * hScale,
            28);

        // Waist ring
        Editor::SceneTools::DrawCircleInto(
            rings,
            toWorld(0.0f, heightMeters * 0.62f, 0.0f),
            axisX, 0.165f * waistScale.x * hScale,
            axisZ, 0.125f * waistScale.z * hScale,
            28);

        // Hip ring
        Editor::SceneTools::DrawCircleInto(
            rings,
            toWorld(0.0f, heightMeters * 0.53f, 0.0f),
            axisX, 0.19f * hipScale.x * hScale,
            axisZ, 0.14f * hipScale.z * hScale,
            28);

        // Crown / Head proportion ring
        Editor::SceneTools::DrawCircleInto(
            rings,
            toWorld(0.0f, heightMeters * 0.94f, 0.0f),
            axisX, 0.115f * headScale.x * hScale,
            axisZ, 0.125f * headScale.z * hScale,
            24);
    }

    // 3. Live 3D Skeleton overlay when ShowSkeleton is active.
    if (comp->ShowSkeleton)
    {
        if (!TryDrawLiveSkeletonOverlay(context, world, entity, origin, frame.Rotation, frame.Scale))
        {
            DrawProceduralSkeletonOverlay(context, *comp, sculpt, origin, frame.Rotation, heightMeters);
        }
    }

    // 4. Cloth wind direction arrow when cloth physics and wind are active.
    if (comp->MovingCloth && std::isfinite(comp->ClothWindStrength) && comp->ClothWindStrength > 0.01f)
    {
        const float windMag = std::clamp(comp->ClothWindStrength, 0.05f, 2.0f);
        const float windRad = Mathematics::ToRadians(
            std::isfinite(comp->ClothWindDirectionDeg) ? comp->ClothWindDirectionDeg : 0.0f);
        const Vector3 windDirLocal(std::sin(windRad), 0.0f, std::cos(windRad));
        const Vector3 windPerpLocal(std::cos(windRad), 0.0f, -std::sin(windRad));

        const Vector3 windDir = (axisX * windDirLocal.x + axisZ * windDirLocal.z).NormalizeOr(Vector3(0.0f, 0.0f, 1.0f));
        const Vector3 windPerp = (axisX * windPerpLocal.x + axisZ * windPerpLocal.z).NormalizeOr(Vector3(1.0f, 0.0f, 0.0f));

        const float yWind = heightMeters * 0.66f;
        const float arrowLen = (0.35f + 0.35f * windMag) * hScale;
        const GizmoPoint windStart = toWorld(0.0f, yWind, 0.0f) - windDir * (0.48f * hScale);
        const GizmoPoint windEnd = windStart + windDir * arrowLen;
        const float headSize = 0.10f * hScale;

        const Color kWindColor(0.38f, 0.90f, 0.72f, 0.92f);
        GizmoLineBatch wind(context, kWindColor, kWindThickness);
        wind.AddLine(windStart, windEnd);
        wind.AddLine(windEnd, windEnd - windDir * headSize + windPerp * (headSize * 0.55f));
        wind.AddLine(windEnd, windEnd - windDir * headSize - windPerp * (headSize * 0.55f));

        // Twin breeze streamlines flanking the main wind vector.
        const Vector3 upperOffset = axisY * (0.08f * hScale);
        const Vector3 lowerOffset = axisY * (-0.08f * hScale);
        wind.AddLine(windStart + upperOffset + windDir * (0.08f * hScale),
                     windEnd + upperOffset - windDir * (0.14f * hScale));
        wind.AddLine(windStart + lowerOffset + windDir * (0.08f * hScale),
                     windEnd + lowerOffset - windDir * (0.14f * hScale));
    }
}

} // namespace GameEngine::CrayonHumans
