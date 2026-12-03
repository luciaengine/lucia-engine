#include "../Source/Engine/Rendering/Decals/DecalProjection.h"
#include <gtest/gtest.h>

namespace GameEngine::Engine::Renderer
{
using namespace Mathematics;

TEST(DecalProjection, FadesFromTheAuthoredDistanceToTheDrawLimit)
{
    EXPECT_FLOAT_EQ(DecalDistanceFade(1000, 0, 0.5f), 1.0f);
    EXPECT_FLOAT_EQ(DecalDistanceFade(2, 8, 0.5f), 1.0f);
    EXPECT_FLOAT_EQ(DecalDistanceFade(6, 8, 0.5f), 0.5f);
    EXPECT_FLOAT_EQ(DecalDistanceFade(8, 8, 1), 0.0f);
    EXPECT_FLOAT_EQ(DecalDistanceFade(7, 8, 1), 1.0f);
}

TEST(DecalProjection, ClipsTheDrawToTheCameraViewport)
{
    const Rect viewport{20, 10, 160, 80};
    EXPECT_EQ(ProjectDecalBounds(Matrix4x4::Identity(), viewport), (Rect{60, 30, 80, 40}));
    EXPECT_TRUE(ProjectDecalBounds(Matrix4x4::Translation({4, 0, 0}), viewport).IsEmpty());
}

TEST(DecalProjection, CameraInsideTheProjectorCoversTheViewport)
{
    const auto projection = Matrix4x4::PerspectiveReverseZ(1.0f, 1.0f, 0.1f, 100.0f);
    const Rect viewport{0, 0, 64, 64};
    EXPECT_EQ(ProjectDecalBounds(projection, viewport), viewport);
    EXPECT_TRUE(ProjectDecalBounds(projection * Matrix4x4::Translation({0, 0, -2}), viewport).IsEmpty());
}

TEST(DecalProjection, ReconstructsLocalCoordinatesOnARotatedWall)
{
    const Rect viewport{0, 0, 128, 128};
    const auto camera = Matrix4x4::PerspectiveReverseZ(1.0f, 1.0f, 0.1f, 100.0f);
    Matrix4x4 wall;
    wall[0] = {2, 0, 0, 0};
    wall[1] = {0, 0, -0.5f, 0};
    wall[2] = {0, 4, 0, 0};
    wall[3] = {0, 0, 8, 1};
    Matrix4x4 clipToLocal;
    Rect bounds;
    ASSERT_TRUE(BuildDecalProjection(camera * wall, viewport, clipToLocal, bounds));
    const auto clip = camera.Transform({0.5f, -1.0f, 8.0f, 1});
    const auto local = clipToLocal.Transform({clip.x / clip.w, clip.y / clip.w, clip.z / clip.w, 1});
    EXPECT_NEAR(local.x / local.w, 0.25f, 1e-5f);
    EXPECT_NEAR(local.y / local.w, 0.0f, 1e-5f);
    EXPECT_NEAR(local.z / local.w, -0.25f, 1e-5f);
    wall[1] = {};
    EXPECT_FALSE(BuildDecalProjection(camera * wall, viewport, clipToLocal, bounds));
}
}
