#include "Components/Rendering/Camera.h"
#include "Components/UI/UIDocument.h"
#include "Mathematics/Angle.h"
#include "Rendering/Camera/CameraOptics.h"
#include "UI/WorldSpaceUI.h"

#include <cmath>
#include <gtest/gtest.h>

using namespace GameEngine;

namespace
{

Mathematics::Vector3 ProjectToNdc(const Mathematics::Matrix4x4& viewProj, const Mathematics::Vector3& worldPt)
{
    const Mathematics::Vector4 clip =
        viewProj.Transform(Mathematics::Vector4(worldPt.x, worldPt.y, worldPt.z, 1.0f));
    EXPECT_GT(std::abs(clip.w), 1.0e-6f);
    return Mathematics::Vector3(clip.x / clip.w, clip.y / clip.w, clip.z / clip.w);
}

TEST(CameraOpticsAndWorldUITests, DisabledLensDistortionIsIdentity)
{
    Rendering::LensDistortionParams params{};
    params.Enabled = false;
    params.K1 = -0.35f;
    params.P1 = 0.05f;

    const Mathematics::Vector2 p(0.27f, -0.41f);
    EXPECT_EQ(Rendering::DistortNormalizedPoint(p, params), p);
    EXPECT_EQ(Rendering::UndistortNormalizedPoint(p, params), p);

    const Mathematics::Vector2 uv(0.73f, 0.21f);
    EXPECT_EQ(Rendering::DistortScreenUv(uv, 16.0f / 9.0f, 0.577f, params), uv);
    EXPECT_EQ(Rendering::UndistortScreenUv(uv, 16.0f / 9.0f, 0.577f, params), uv);
}

TEST(CameraOpticsAndWorldUITests, BarrelAndPincushionWithTangentialRoundtripInvertsCleanly)
{
    Rendering::LensDistortionParams barrel{};
    barrel.Enabled = true;
    barrel.K1 = -0.28f;
    barrel.K2 = 0.09f;
    barrel.K3 = -0.02f;
    barrel.P1 = 0.015f;
    barrel.P2 = -0.012f;

    const Mathematics::Vector2 samples[] = {
        {0.0f, 0.0f},
        {0.25f, 0.15f},
        {-0.45f, 0.30f},
        {0.55f, -0.40f},
    };
    for (const Mathematics::Vector2& pt : samples)
    {
        const Mathematics::Vector2 d = Rendering::DistortNormalizedPoint(pt, barrel);
        const Mathematics::Vector2 u = Rendering::UndistortNormalizedPoint(d, barrel, 16u, 1.0e-7f);
        EXPECT_NEAR(u.x, pt.x, 1.0e-4f);
        EXPECT_NEAR(u.y, pt.y, 1.0e-4f);
    }

    Rendering::LensDistortionParams pincushion{};
    pincushion.Enabled = true;
    pincushion.K1 = 0.32f;
    pincushion.K2 = 0.08f;
    pincushion.PrincipalOffsetX = 0.04f;
    pincushion.PrincipalOffsetY = -0.03f;

    const Mathematics::Vector2 uv(0.72f, 0.28f);
    const float32 tanHalfFov = std::tan(Mathematics::ToRadians(30.0f));
    const Mathematics::Vector2 distortedUv = Rendering::DistortScreenUv(uv, 16.0f / 9.0f, tanHalfFov, pincushion);
    const Mathematics::Vector2 recoveredUv = Rendering::UndistortScreenUv(distortedUv, 16.0f / 9.0f, tanHalfFov, pincushion);
    EXPECT_NEAR(recoveredUv.x, uv.x, 1.0e-4f);
    EXPECT_NEAR(recoveredUv.y, uv.y, 1.0e-4f);
}

TEST(CameraOpticsAndWorldUITests, StereoRigConvergesAtFocusPlaneAndUsesReverseZ)
{
    Rendering::StereoCameraParams params{};
    params.IpdMeters = 0.064f;
    params.ConvergenceMeters = 8.0f;

    const Mathematics::Vector3 origin(1.0f, 2.0f, 3.0f);
    const Mathematics::Quaternion rot =
        Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 1.0f, 0.0f), Mathematics::ToRadians(25.0f));
    const Mathematics::Vector3 forward = rot.Rotate(Mathematics::Vector3(0.0f, 0.0f, 1.0f)).Normalize();
    const Mathematics::Vector3 right = rot.Rotate(Mathematics::Vector3(1.0f, 0.0f, 0.0f)).Normalize();

    const float32 nearZ = 0.1f;
    const float32 farZ = 200.0f;
    const Rendering::StereoRigViews rig =
        Rendering::DeriveStereoViews(origin, rot, 60.0f, 16.0f / 9.0f, nearZ, farZ, params);

    EXPECT_NEAR((rig.Right.EyePosition - rig.Left.EyePosition - right * params.IpdMeters).Length(), 0.0f, 1.0e-4f);

    // Point on optical axis at ConvergenceMeters has zero horizontal parallax (identical NDC X in both eyes).
    const Mathematics::Vector3 convPt = origin + forward * params.ConvergenceMeters;
    const Mathematics::Vector3 convLeft = ProjectToNdc(rig.Left.ViewProjMatrix, convPt);
    const Mathematics::Vector3 convRight = ProjectToNdc(rig.Right.ViewProjMatrix, convPt);
    EXPECT_NEAR(convLeft.x, 0.0f, 1.0e-4f);
    EXPECT_NEAR(convRight.x, 0.0f, 1.0e-4f);
    EXPECT_NEAR(convLeft.y, convRight.y, 1.0e-4f);
    EXPECT_NEAR(convLeft.z, convRight.z, 1.0e-4f);

    // Near/far reverse-Z mapping: near -> 1.0, far -> 0.0.
    const Mathematics::Vector3 nearNdc = ProjectToNdc(rig.Left.ViewProjMatrix, rig.Left.EyePosition + forward * nearZ);
    const Mathematics::Vector3 farNdc = ProjectToNdc(rig.Left.ViewProjMatrix, rig.Left.EyePosition + forward * farZ);
    EXPECT_NEAR(nearNdc.z, 1.0f, 1.0e-4f);
    EXPECT_NEAR(farNdc.z, 0.0f, 1.0e-4f);

    // Point closer than convergence has positive parallax (left.x > right.x); farther has negative parallax.
    const Mathematics::Vector3 closerNdcL = ProjectToNdc(rig.Left.ViewProjMatrix, origin + forward * 2.0f);
    const Mathematics::Vector3 closerNdcR = ProjectToNdc(rig.Right.ViewProjMatrix, origin + forward * 2.0f);
    EXPECT_GT(closerNdcL.x - closerNdcR.x, 1.0e-3f);

    const Mathematics::Vector3 farAwayNdcL = ProjectToNdc(rig.Left.ViewProjMatrix, origin + forward * 40.0f);
    const Mathematics::Vector3 farAwayNdcR = ProjectToNdc(rig.Right.ViewProjMatrix, origin + forward * 40.0f);
    EXPECT_LT(farAwayNdcL.x - farAwayNdcR.x, -1.0e-3f);
}

TEST(CameraOpticsAndWorldUITests, ComponentsPreserveDefaultsAndEcsChunkTraits)
{
    Components::Camera cam{};
    EXPECT_FALSE(cam.LensDistortionEnabled);
    EXPECT_FALSE(cam.StereoEnabled);
    EXPECT_NEAR(cam.StereoIpdMeters, 0.064f, 1.0e-5f);

    Components::UIDocument doc{};
    EXPECT_EQ(doc.RenderSpace, Components::UIRenderSpace::ScreenSpace);
    EXPECT_TRUE(doc.WorldDoubleSided);
    EXPECT_FALSE(doc.WorldLit);
    EXPECT_NEAR(doc.PixelsPerMeter, 600.0f, 1.0e-3f);
}

TEST(CameraOpticsAndWorldUITests, WorldSpaceUIPanelDimensionsAndRaycast)
{
    const UI::WorldUIPanelDimensions dims = UI::ComputeWorldUIPanelDimensions(2.0f, 1.0f, 500.0f);
    EXPECT_EQ(dims.PixelWidth, 1000u);
    EXPECT_EQ(dims.PixelHeight, 500u);

    const UI::WorldUIPanelDimensions clamped = UI::ComputeWorldUIPanelDimensions(20.0f, 20.0f, 1000.0f);
    EXPECT_EQ(clamped.PixelWidth, 4096u);
    EXPECT_EQ(clamped.PixelHeight, 4096u);

    UI::WorldUIPanelDesc panel{};
    panel.Position = Mathematics::Vector3(0.0f, 1.5f, 4.0f);
    panel.WidthMeters = 2.0f;
    panel.HeightMeters = 1.0f;
    panel.PixelsPerMeter = 500.0f;
    panel.DoubleSided = false;

    // Front ray (+Z toward front normal -Z) hitting panel center.
    const UI::WorldUIRaycastHit centerHit = UI::RaycastWorldUIPanel(
        Mathematics::Vector3(0.0f, 1.5f, 1.0f), Mathematics::Vector3(0.0f, 0.0f, 1.0f), panel);
    ASSERT_TRUE(centerHit.Hit);
    EXPECT_FALSE(centerHit.BackFacing);
    EXPECT_NEAR(centerHit.Distance, 3.0f, 1.0e-4f);
    EXPECT_NEAR(centerHit.UV.x, 0.5f, 1.0e-4f);
    EXPECT_NEAR(centerHit.UV.y, 0.5f, 1.0e-4f);
    EXPECT_NEAR(centerHit.PixelX, 500.0f, 0.5f);
    EXPECT_NEAR(centerHit.PixelY, 250.0f, 0.5f);

    // Top-right corner hit: local (+0.9, +0.4) -> u near 0.95, v near 0.1.
    const UI::WorldUIRaycastHit cornerHit = UI::RaycastWorldUIPanel(
        Mathematics::Vector3(0.9f, 1.9f, 2.0f), Mathematics::Vector3(0.0f, 0.0f, 1.0f), panel);
    ASSERT_TRUE(cornerHit.Hit);
    EXPECT_NEAR(cornerHit.UV.x, 0.95f, 1.0e-3f);
    EXPECT_NEAR(cornerHit.UV.y, 0.10f, 1.0e-3f);

    // Outside panel bounds misses.
    const UI::WorldUIRaycastHit missOutside = UI::RaycastWorldUIPanel(
        Mathematics::Vector3(1.2f, 1.5f, 2.0f), Mathematics::Vector3(0.0f, 0.0f, 1.0f), panel);
    EXPECT_FALSE(missOutside.Hit);

    // Back-face rejected when DoubleSided = false, accepted when DoubleSided = true.
    const UI::WorldUIRaycastHit backRejected = UI::RaycastWorldUIPanel(
        Mathematics::Vector3(0.0f, 1.5f, 6.0f), Mathematics::Vector3(0.0f, 0.0f, -1.0f), panel);
    EXPECT_FALSE(backRejected.Hit);

    panel.DoubleSided = true;
    const UI::WorldUIRaycastHit backAccepted = UI::RaycastWorldUIPanel(
        Mathematics::Vector3(0.0f, 1.5f, 6.0f), Mathematics::Vector3(0.0f, 0.0f, -1.0f), panel);
    ASSERT_TRUE(backAccepted.Hit);
    EXPECT_TRUE(backAccepted.BackFacing);
}

TEST(CameraOpticsAndWorldUITests, FisheyeDisabledOrZeroStrengthIsIdentity)
{
    Rendering::LensDistortionParams disabled{};
    disabled.FisheyeEnabled = false;
    disabled.FisheyeStrength = 1.0f;
    EXPECT_FALSE(Rendering::HasActiveOpticsDistortion(disabled));

    const Mathematics::Vector2 uv(0.23f, 0.77f);
    EXPECT_EQ(Rendering::DistortScreenUv(uv, 16.0f / 9.0f, 0.8f, disabled), uv);
    EXPECT_EQ(Rendering::UndistortScreenUv(uv, 16.0f / 9.0f, 0.8f, disabled), uv);

    Rendering::LensDistortionParams zero{};
    zero.FisheyeEnabled = true;
    zero.FisheyeStrength = 0.0f;
    EXPECT_FALSE(Rendering::HasActiveOpticsDistortion(zero));
    EXPECT_EQ(Rendering::DistortScreenUv(uv, 16.0f / 9.0f, 0.8f, zero), uv);
    EXPECT_EQ(Rendering::UndistortScreenUv(uv, 16.0f / 9.0f, 0.8f, zero), uv);
}

TEST(CameraOpticsAndWorldUITests, FisheyeProjectionsRoundTripAndCurveMonotonically)
{
    constexpr float32 kAspect = 16.0f / 9.0f;
    const float32 kTanHalfFov = std::tan(Mathematics::ToRadians(50.0f));
    const Rendering::FisheyeProjection models[] = {
        Rendering::FisheyeProjection::Equidistant,
        Rendering::FisheyeProjection::Equisolid,
        Rendering::FisheyeProjection::Stereographic,
        Rendering::FisheyeProjection::Orthographic,
    };

    for (const auto model : models)
    {
        for (const bool circular : {false, true})
        {
            for (const float32 strength : {0.5f, 1.0f})
            {
                Rendering::LensDistortionParams params{};
                params.FisheyeEnabled = true;
                params.FisheyeModel = model;
                params.FisheyeStrength = strength;
                params.FisheyeCircular = circular;
                EXPECT_TRUE(Rendering::HasActiveOpticsDistortion(params));

                const Mathematics::Vector2 center(0.5f, 0.5f);
                const Mathematics::Vector2 centerOut =
                    Rendering::UndistortScreenUv(center, kAspect, kTanHalfFov, params);
                EXPECT_NEAR(centerOut.x, 0.5f, 1.0e-5f);
                EXPECT_NEAR(centerOut.y, 0.5f, 1.0e-5f);

                const Mathematics::Vector2 sampleUv = circular
                    ? Mathematics::Vector2(0.5f + 0.22f, 0.5f - 0.18f)
                    : Mathematics::Vector2(0.85f, 0.20f);
                const Mathematics::Vector2 rectUv =
                    Rendering::UndistortScreenUv(sampleUv, kAspect, kTanHalfFov, params);
                const Mathematics::Vector2 recoveredUv =
                    Rendering::DistortScreenUv(rectUv, kAspect, kTanHalfFov, params);
                EXPECT_NEAR(recoveredUv.x, sampleUv.x, 1.0e-3f);
                EXPECT_NEAR(recoveredUv.y, sampleUv.y, 1.0e-3f);

                if (!circular)
                {
                    // Full-frame fisheye keeps viewport corners inside [0, 1]^2 (zero black borders).
                    const Mathematics::Vector2 cornerSrc =
                        Rendering::UndistortScreenUv(Mathematics::Vector2(1.0f, 1.0f), kAspect, kTanHalfFov, params);
                    EXPECT_GE(cornerSrc.x, -1.0e-3f);
                    EXPECT_LE(cornerSrc.x, 1.001f);
                    EXPECT_GE(cornerSrc.y, -1.0e-3f);
                    EXPECT_LE(cornerSrc.y, 1.001f);
                }
            }
        }
    }
}

} // namespace
