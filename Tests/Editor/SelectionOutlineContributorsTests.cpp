#include <gtest/gtest.h>

#include "SceneView/SelectionOutlineContributors.h"

#include "Components/Hierarchy.h"
#include "Components/Transform.h"
#include "ECS/DisabledInHierarchySystem.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Mathematics/Angle.h"
#include "Mathematics/MatrixOps.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/WorldPosition.h"
#include "Rendering/Camera/CameraTypes.h"
#include "SceneView/SceneViewCameraRig.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace
{
using GameEngine::Components::Parent;
using GameEngine::Components::Transform;
using GameEngine::ECS::DisabledInHierarchySystem;
using GameEngine::ECS::Entity;
using GameEngine::ECS::EntityHandle;
using GameEngine::ECS::World;
using GameEngine::Editor::CollectSelectionOutlineContributors;

EntityHandle MakeOutlinedNode(World& world, EntityHandle parent = {})
{
    const EntityHandle entity = world.CreateEntity();
    world.AddComponentImmediate<Transform>(entity, Transform{});
    if (parent.IsValid())
        world.AddComponentImmediate<Parent>(entity, Parent{parent});
    return entity;
}
} // namespace

// A selected parent outlines its subtree less the children switched off on their own. Switched off
// itself while it stays selected or hovered, it outlines nothing, and neither do its children, which
// the hierarchy pass takes out with it.
TEST(SelectionOutlineContributorsTests, EntitiesInactiveInTheHierarchyDrawNoOutline)
{
    World world;
    DisabledInHierarchySystem pass;
    const EntityHandle parent = MakeOutlinedNode(world);
    const EntityHandle child = MakeOutlinedNode(world, parent);
    const EntityHandle switchedOffChild = MakeOutlinedNode(world, parent);
    Entity(&world, switchedOffChild).SetEnabled(false);
    const EntityHandle selection[] = {parent};
    const EntityHandle descendants[] = {child, switchedOffChild};
    std::vector<EntityHandle> contributors;

    CollectSelectionOutlineContributors(world, {selection, descendants, {}, {}, true}, contributors);
    EXPECT_EQ(contributors, (std::vector<EntityHandle>{parent, child}));

    Entity(&world, parent).SetEnabled(false);
    pass.Update(world, 0.0f);
    CollectSelectionOutlineContributors(world, {selection, descendants, {}, {}, true}, contributors);
    EXPECT_TRUE(contributors.empty()) << "a switched-off parent and its children draw no outline";

    CollectSelectionOutlineContributors(world, {{}, {}, parent, descendants, true}, contributors);
    EXPECT_TRUE(contributors.empty()) << "hovering it outlines nothing either";
}

namespace
{
using GameEngine::Components::WorldTransform;
using GameEngine::Mathematics::Matrix4x4;
using GameEngine::Mathematics::Quaternion;
using GameEngine::Mathematics::Vector3;
using GameEngine::Mathematics::Vector3F64;
using GameEngine::Mathematics::WorldPosition;
using GameEngine::Rendering::CameraData;

constexpr double kViewWidthPixels = 1920.0;
constexpr double kViewHeightPixels = 1080.0;

struct PixelPoint
{
    double X = 0.0;
    double Y = 0.0;
};

// A Scene View camera at `eye`, built as SceneViewController builds it: the double yaw and pitch view, the
// reverse-Z projection, then SetCameraEye with the exact eye.
CameraData SceneViewCamera(const WorldPosition& eye, double yawDeg, double pitchDeg)
{
    CameraData camera{};
    camera.view = GameEngine::Editor::CameraRig::BuildViewMatrixLH(eye, yawDeg, pitchDeg);
    camera.proj = GameEngine::Mathematics::MakePerspectiveLH_ZO_ReverseZ(
        GameEngine::Mathematics::ToRadians(60.0f), static_cast<float>(kViewWidthPixels / kViewHeightPixels), 0.1f, 1000.0f);
    camera.viewProj = camera.proj * camera.view;
    GameEngine::Engine::Renderer::SetCameraEye(camera, eye);
    return camera;
}

PixelPoint PixelOfClip(double x, double y, double w)
{
    return {(x / w * 0.5 + 0.5) * kViewWidthPixels, (0.5 - y / w * 0.5) * kViewHeightPixels};
}

// The pixel of `local` on the mesh of `transform` through the selection mask's matrix.
PixelPoint MaskPixel(const Matrix4x4& clipFromLocal, const Vector3& local)
{
    double clip[4] = {};
    for (int row = 0; row < 4; ++row)
        clip[row] = static_cast<double>(clipFromLocal[0][row]) * local.x +
                    static_cast<double>(clipFromLocal[1][row]) * local.y +
                    static_cast<double>(clipFromLocal[2][row]) * local.z + static_cast<double>(clipFromLocal[3][row]);
    return PixelOfClip(clip[0], clip[1], clip[3]);
}

// Row `row` of the upper 3x3 of the column-major `matrix` times `point`, in double.
template <typename ColumnMajorMatrix>
double RotatedRow(const ColumnMajorMatrix& matrix, const Vector3F64& point, int row)
{
    return static_cast<double>(matrix[0][row]) * point.X + static_cast<double>(matrix[1][row]) * point.Y +
           static_cast<double>(matrix[2][row]) * point.Z;
}

// The exact pixel of the same point: the world point and its offset from the exact eye in double, then the
// camera's rotation and projection in double.
PixelPoint ExactPixel(const CameraData& camera, const WorldTransform& transform, const Vector3& local)
{
    const Vector3F64 offset = transform.Position.ExactOffsetFrom(GameEngine::Engine::Renderer::CameraEye(camera));
    const Vector3F64 localPoint{local.x, local.y, local.z};
    const Vector3F64 fromEye{RotatedRow(transform.Basis, localPoint, 0) + offset.X,
                             RotatedRow(transform.Basis, localPoint, 1) + offset.Y,
                             RotatedRow(transform.Basis, localPoint, 2) + offset.Z};
    const double viewPoint[4] = {RotatedRow(camera.viewRel, fromEye, 0), RotatedRow(camera.viewRel, fromEye, 1),
                                 RotatedRow(camera.viewRel, fromEye, 2), 1.0};
    double clip[4] = {};
    for (int row = 0; row < 4; ++row)
        for (int k = 0; k < 4; ++k)
            clip[row] += static_cast<double>(camera.proj[k][row]) * viewPoint[k];
    return PixelOfClip(clip[0], clip[1], clip[3]);
}

// The largest distance in pixels between the mask's corners of a rotated 1 m box and their exact pixels.
double LargestMaskCornerError(const CameraData& camera, const WorldTransform& transform)
{
    const Matrix4x4 clipFromLocal = GameEngine::Editor::SelectionMaskClipFromLocal(camera, transform);
    double largest = 0.0;
    for (int corner = 0; corner < 8; ++corner)
    {
        const Vector3 local{(corner & 1) ? 0.5f : -0.5f, (corner & 2) ? 0.5f : -0.5f, (corner & 4) ? 0.5f : -0.5f};
        const PixelPoint mask = MaskPixel(clipFromLocal, local);
        const PixelPoint exact = ExactPixel(camera, transform, local);
        largest = std::max(largest, std::hypot(mask.X - exact.X, mask.Y - exact.Y));
    }
    return largest;
}

// A box 3 m in front of `eye`, turned 30 degrees about Y, at an offset that does not round like the eye in 32 bits.
WorldTransform BoxInFrontOf(const WorldPosition& eye)
{
    const WorldPosition position{eye.X + 0.0125, eye.Y + 0.2375, eye.Z + 3.0};
    const Transform local = Transform::FromTRS(
        position, Quaternion::FromAxisAngle(Vector3{0.0f, 1.0f, 0.0f}, GameEngine::Mathematics::ToRadians(30.0f)),
        Vector3{1.0f, 1.0f, 1.0f});
    WorldTransform transform{};
    GameEngine::Components::ComposeWorldPose(WorldTransform{}, local, transform);
    return transform;
}
} // namespace

// The mask must cover what the mesh pass covers, so each mesh corner lands on its exact pixel. 300 km out a 32-bit
// world position is 31 mm coarse: a mask drawn through the 32-bit world matrices is pixels off the mesh at 3 m.
TEST(SelectionMaskClipFromLocal, ABoxThreeHundredKilometersOutLandsOnItsExactPixels)
{
    const WorldPosition eye{299999.9875, 4.0125, 300001.98125};
    const CameraData camera = SceneViewCamera(eye, 90.0, -5.0);
    EXPECT_LT(LargestMaskCornerError(camera, BoxInFrontOf(eye)), 1.0);
}

TEST(SelectionMaskClipFromLocal, ABoxNearTheOriginLandsOnItsExactPixels)
{
    const WorldPosition eye{2.5, 4.0125, -1.75};
    const CameraData camera = SceneViewCamera(eye, 90.0, -5.0);
    EXPECT_LT(LargestMaskCornerError(camera, BoxInFrontOf(eye)), 1.0);
}
