#include "Scene/CameraFollow.h"
#include "Scene/CameraShaker.h"
#include "UI/WorldMarker.h"

#include <gtest/gtest.h>

using namespace GameEngine::Scene;
using namespace GameEngine::UI;
using GameEngine::Mathematics::Matrix4x4;
using GameEngine::Mathematics::Vector3;

TEST(CameraAndWorldMarkerTests, ShakerIsTransformIndependentAndPresetsRoundTrip)
{
    ShakeParams loaded{};
    std::string err;
    ASSERT_TRUE(ShakeParams::FromJsonString(ShakeParams::FromPreset(ShakePreset::Explosion).ToJsonString(), loaded, &err)) << err;
    EXPECT_EQ(loaded.Name, "explosion");

    CameraShaker shaker;
    shaker.TriggerPreset(ShakePreset::Impact, 1.0f, 7);
    shaker.AddTrauma(0.8f);
    const ShakeOffset offset = shaker.Update(0.05f);
    EXPECT_GT(offset.Position.Length(), 0.0f);
    EXPECT_LT(shaker.Trauma(), 0.8f);
}

TEST(CameraAndWorldMarkerTests, CameraFollowAvoidsObstaclesAndClampsBounds)
{
    CameraFollow follow;
    CameraFollowSettings settings{};
    settings.Offset = Vector3(0.0f, 2.0f, -10.0f);
    settings.SmoothTime = 0.05f;
    settings.ObstaclePullInPadding = 0.5f;

    follow.Reset(Vector3(0.0f, 2.0f, -10.0f));
    const Vector3 pulled = follow.Update(
        Vector3(0.0f, 0.0f, 0.0f),
        settings,
        1.0f / 60.0f,
        [](const Vector3&, const Vector3&, float) { return 4.0f; });
    EXPECT_LT(pulled.Length(), 4.5f);
}

TEST(CameraAndWorldMarkerTests, WorldMarkerClampsOffScreenAndBehindCamera)
{
    const Matrix4x4 view = Matrix4x4::LookAt(Vector3(0, 0, -5), Vector3(0, 0, 0), Vector3(0, 1, 0));
    const Matrix4x4 proj = Matrix4x4::PerspectiveReverseZ(1.0f, 16.0f / 9.0f, 0.1f, 500.0f);
    const Matrix4x4 vp = Matrix4x4(proj.GetGLM() * view.GetGLM());

    WorldMarkerConfig cfg{};
    cfg.ViewportWidth = 1280.0f;
    cfg.ViewportHeight = 720.0f;
    cfg.ClampShape = MarkerClampShape::Rectangle;

    const auto front = ProjectWorldMarker(Vector3(0, 0, 0), Vector3(0, 0, -5), vp, cfg);
    EXPECT_FALSE(front.OffScreen);
    EXPECT_FALSE(front.BehindCamera);
    EXPECT_NEAR(front.ScreenPosition.x, 640.0f, 2.0f);

    const auto behind = ProjectWorldMarker(Vector3(0, 0, -20), Vector3(0, 0, -5), vp, cfg);
    EXPECT_TRUE(behind.BehindCamera);
    EXPECT_TRUE(behind.OffScreen);
    EXPECT_GE(behind.ScreenPosition.x, cfg.SafeMarginLeft);
    EXPECT_LE(behind.ScreenPosition.x, cfg.ViewportWidth - cfg.SafeMarginRight);
}
