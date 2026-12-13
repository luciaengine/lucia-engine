#include <gtest/gtest.h>

#include <cmath>
#include <cstring>

#include "Engine/Rendering/RenderOrigin.h"
#include "Mathematics/MatrixOps.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Mathematics/WorldPosition.h"
#include "Rendering/Camera/CameraTypes.h"
#include "SceneView/SceneViewCameraRig.h"
#include "SceneView/SceneViewGridPushBlock.h"

namespace
{

using GameEngine::MakeSceneViewGridPushBlock;
using GameEngine::Mathematics::Vector3;
using GameEngine::Mathematics::Vector4;
using GameEngine::Mathematics::WorldPosition;
using GameEngine::Rendering::CameraData;

constexpr double kYawDegrees = 90.0;
constexpr double kPitchDegrees = -20.0;
constexpr float kFovRadians = 1.0471976f;
constexpr float kAspect = 16.0f / 9.0f;
constexpr float kNear = 0.1f;
constexpr float kFar = 200.0f;
constexpr float kOpacity = 1.0f;
constexpr GameEngine::uint32 kOpaqueGray = 0xFF808080u;

// A Scene View camera block at `eye`, built as the Scene View controller builds it.
CameraData MakeSceneViewCamera(const WorldPosition& eye)
{
    CameraData camera{};
    camera.view = GameEngine::Editor::CameraRig::BuildViewMatrixLH(eye, kYawDegrees, kPitchDegrees);
    camera.proj = GameEngine::Mathematics::MakePerspectiveLH_ZO_ReverseZ(kFovRadians, kAspect, kNear, kFar);
    camera.viewProj = camera.proj * camera.view;
    GameEngine::Engine::Renderer::SetCameraEye(camera, eye);
    return camera;
}

// The eye's offset from the origin of its render-origin sector, in double.
GameEngine::Mathematics::Vector3F64 ExactEyeFromRenderOrigin(const CameraData& camera, const WorldPosition& eye)
{
    const WorldPosition origin = WorldPosition::FromSector(
        GameEngine::Engine::Renderer::CameraRenderOriginSector(camera), Vector3{});
    return eye.ExactOffsetFrom(origin);
}

} // namespace

// A far eye: the block holds the eye relative to the render origin and the inverse of the relative
// view-projection, so the grid shader unprojects with fp32 values near the eye.
TEST(SceneViewGridPushBlock, FarEyeIsTheExactOffsetFromTheRenderOrigin)
{
    constexpr double kEyeTolerance = 1.0e-6;
    constexpr double kUnprojectTolerance = 1.0e-3;
    const WorldPosition eye{300000.3, 2.0, 300000.7};
    const CameraData camera = MakeSceneViewCamera(eye);

    const GameEngine::SceneViewGridPushBlock block = MakeSceneViewGridPushBlock(camera, eye, kOpacity, kOpaqueGray);

    const GameEngine::Mathematics::Vector3F64 eyeOffset = ExactEyeFromRenderOrigin(camera, eye);
    EXPECT_NEAR(block.Eye.x, eyeOffset.X, kEyeTolerance);
    EXPECT_NEAR(block.Eye.y, eyeOffset.Y, kEyeTolerance);
    EXPECT_NEAR(block.Eye.z, eyeOffset.Z, kEyeTolerance);

    // The view center on the near plane (reverse-Z: NDC z = 1) is the eye plus the near distance
    // along the view direction, in the render origin's frame.
    const Vector4 nearCenter = block.InverseViewProjection.Transform(Vector4(0.0f, 0.0f, 1.0f, 1.0f));
    const Vector3 forward(camera.view[0][2], camera.view[1][2], camera.view[2][2]);
    EXPECT_NEAR(nearCenter.x / nearCenter.w, eyeOffset.X + kNear * forward.x, kUnprojectTolerance);
    EXPECT_NEAR(nearCenter.y / nearCenter.w, eyeOffset.Y + kNear * forward.y, kUnprojectTolerance);
    EXPECT_NEAR(nearCenter.z / nearCenter.w, eyeOffset.Z + kNear * forward.z, kUnprojectTolerance);
}

// The lines and the axes read world coordinates: the cell's offset is the render origin modulo the 10 m cell (3D) or
// modulo 10^(k+3) for the zoom's decade k (2D), and the axes read the render origin itself.
TEST(SceneViewGridPushBlock, FarOriginIsReducedModuloTheCells)
{
    constexpr double kOriginTolerance = 1.0e-6;
    constexpr float kOrthoHeight = 20.0f;      // cell decade 10^-1, so the 2D modulus is 100 m
    constexpr float kViewportHeight = 1080.0f;
    constexpr float kSectorOrigin = 300032.0f; // sector 293 of 1024 m
    const WorldPosition eye{300000.3, 2.0, 300000.7};
    const CameraData camera = MakeSceneViewCamera(eye);

    const GameEngine::SceneViewGridPushBlock block = MakeSceneViewGridPushBlock(camera, eye, kOpacity, kOpaqueGray);
    EXPECT_NEAR(block.Origin.x, 2.0, kOriginTolerance);
    EXPECT_NEAR(block.Origin.y, 2.0, kOriginTolerance);
    EXPECT_EQ(block.Origin.z, kSectorOrigin);
    EXPECT_EQ(block.Origin.w, kSectorOrigin);
    EXPECT_EQ(block.Eye.w, 0.0f);

    const GameEngine::SceneViewGrid2DPushBlock block2D =
        GameEngine::MakeSceneViewGrid2DPushBlock(camera, kOrthoHeight, kViewportHeight, kOpacity, kOpaqueGray, {});
    EXPECT_NEAR(block2D.Origin.x, 32.0, kOriginTolerance);
    EXPECT_EQ(block2D.Origin.z, kSectorOrigin);
    EXPECT_EQ(block2D.CellsAndPlane.w, -kSectorOrigin);
    EXPECT_EQ(block2D.CellsAndPlane.z, 0.0f) << "no authored cells";
    EXPECT_EQ(block2D.CellHeight, 0.0f);
}

// Authored cells: the block holds the cell size and the render origin's offset from the cells' origin, modulo the
// cell size, so the shader's cell lines stay exact far from the world origin.
TEST(SceneViewGridPushBlock, AuthoredCellsHoldTheirSizeAndTheOriginOffsetModuloTheCell)
{
    constexpr double kOffsetTolerance = 1.0e-5;
    constexpr float kOrthoHeight = 20.0f;
    constexpr float kViewportHeight = 1080.0f;
    const WorldPosition eye{300000.3, 2.0, 300000.7}; // render origin x = 300032, y = 0
    const CameraData camera = MakeSceneViewCamera(eye);
    const Vector4 cells(0.25f, -0.25f, 1.5f, 0.75f); // origin (0.25, -0.25), cells of 1.5 m by 0.75 m

    const GameEngine::SceneViewGrid2DPushBlock block =
        GameEngine::MakeSceneViewGrid2DPushBlock(camera, kOrthoHeight, kViewportHeight, kOpacity, kOpaqueGray, cells);
    EXPECT_EQ(block.CellsAndPlane.z, 1.5f);
    EXPECT_EQ(block.CellHeight, 0.75f);
    EXPECT_NEAR(block.CellsAndPlane.x, 0.25, kOffsetTolerance) << "(300032 - 0.25) modulo 1.5";
    EXPECT_NEAR(block.CellsAndPlane.y, 0.25, kOffsetTolerance) << "(0 + 0.25) modulo 0.75";

    const Vector4 noHeight(0.25f, -0.25f, 1.5f, 0.0f);
    const GameEngine::SceneViewGrid2DPushBlock none = GameEngine::MakeSceneViewGrid2DPushBlock(
        camera, kOrthoHeight, kViewportHeight, kOpacity, kOpaqueGray, noHeight);
    EXPECT_EQ(none.CellsAndPlane.z, 0.0f);
    EXPECT_EQ(none.CellHeight, 0.0f);
}

// An eye more than 512 m above the plane y = 0 is in sector 1 on y: the 3D block holds the plane's height relative to
// that sector's origin.
TEST(SceneViewGridPushBlock, HighEyeHoldsThePlaneHeightRelativeToTheRenderOrigin)
{
    const WorldPosition eye{300000.3, 1500.0, 300000.7};
    const CameraData camera = MakeSceneViewCamera(eye);

    const GameEngine::SceneViewGridPushBlock block = MakeSceneViewGridPushBlock(camera, eye, kOpacity, kOpaqueGray);
    EXPECT_EQ(block.Eye.w, -static_cast<float>(GameEngine::Mathematics::kWorldSectorSize));
}

// In sector (0,0,0) the block holds the bits of the world frame: the 32-bit eye, the inverse of the full-world
// view-projection, and offsets of 0.
TEST(SceneViewGridPushBlock, NearOriginBlockKeepsTheWorldFrameBits)
{
    const WorldPosition eye{10.3, 2.0, 10.3};
    const CameraData camera = MakeSceneViewCamera(eye);

    const GameEngine::SceneViewGridPushBlock block = MakeSceneViewGridPushBlock(camera, eye, kOpacity, kOpaqueGray);
    EXPECT_EQ(block.Eye.x, static_cast<float>(eye.X));
    EXPECT_EQ(block.Eye.y, static_cast<float>(eye.Y));
    EXPECT_EQ(block.Eye.z, static_cast<float>(eye.Z));
    EXPECT_EQ(block.Eye.w, 0.0f);
    const GameEngine::Mathematics::Matrix4x4 inverseWorld = GameEngine::Mathematics::Inverse(camera.viewProj);
    EXPECT_EQ(std::memcmp(block.InverseViewProjection.Data(), inverseWorld.Data(), sizeof(float) * 16), 0);
    EXPECT_EQ(block.Origin.x, 0.0f);
    EXPECT_EQ(block.Origin.y, 0.0f);
    EXPECT_EQ(block.Origin.z, 0.0f);
    EXPECT_EQ(block.Origin.w, 0.0f);
}
