#include "Thumbnails/ModelThumbnail/ModelThumbnailHandler.h"
#include "Thumbnails/ModelThumbnail/ModelThumbnailHandlerShared.h"

#include "AssetCore/GUID.h"
#include "Mathematics/Angle.h"

#include <gtest/gtest.h>

#include <cmath>
#include <string>

namespace
{

using GameEngine::GUID;
using GameEngine::ModelThumbnailHandler;
using namespace GameEngine::ModelThumbnailShared;

constexpr float kFrameDt = 1.0f / 60.0f;

void StepSeconds(float seconds)
{
    const int steps = static_cast<int>(std::lround(seconds / kFrameDt));
    for (int i = 0; i < steps; ++i)
        ModelThumbnailHandler::AdvanceOrbitState(kFrameDt);
}

class ModelThumbnailOrbitTest : public ::testing::Test
{
protected:
    void SetUp() override { ResetState(); }
    void TearDown() override { ResetState(); }

    static void ResetState()
    {
        ModelThumbnailHandler::ClearOrbitFocus();
        ModelThumbnailHandler::ClearMaterialOrbitFocus();
        ModelThumbnailHandler::ClearLensFlareFocus();
        ModelThumbnailHandler::ResetFocusedPreviewPitch();
        ModelThumbnailHandler::SetRotatePreviewsEnabled(true);
        ModelThumbnailHandler::SetOrbitSpeedScale(1.0f);
        ModelThumbnailHandler::SetOrbitVelocity(0.02f);
    }
};

TEST_F(ModelThumbnailOrbitTest, CameraEyeMatchesDefaultAtZeroAndPreservesDistanceAcrossPitch)
{
    const auto baseEye = ComputePreviewCameraEye(0.0f);
    EXPECT_NEAR(baseEye.x, 0.9f, 1e-5f);
    EXPECT_NEAR(baseEye.y, 0.9f, 1e-5f);
    EXPECT_NEAR(baseEye.z, 1.8f, 1e-5f);
    const float baseDist = baseEye.Length();

    const auto upEye = ComputePreviewCameraEye(0.35f);
    EXPECT_GT(upEye.y, baseEye.y);
    EXPECT_NEAR(upEye.Length(), baseDist, 1e-4f);

    const auto downEye = ComputePreviewCameraEye(-0.35f);
    EXPECT_LT(downEye.y, baseEye.y);
    EXPECT_NEAR(downEye.Length(), baseDist, 1e-4f);

    const float maxElevRad = GameEngine::Mathematics::ToRadians(kPreviewMaxElevationDegrees);
    const float expectedMaxY = baseDist * std::sin(maxElevRad);
    const auto clampedUp = ComputePreviewCameraEye(10.0f);
    const auto clampedDown = ComputePreviewCameraEye(-10.0f);
    EXPECT_NEAR(clampedUp.y, expectedMaxY, 1e-4f);
    EXPECT_NEAR(clampedDown.y, -expectedMaxY, 1e-4f);
    EXPECT_NEAR(clampedUp.Length(), baseDist, 1e-4f);
    EXPECT_NEAR(clampedDown.Length(), baseDist, 1e-4f);
}

TEST_F(ModelThumbnailOrbitTest, VerticalDragClampsAndHoldsWhileDragging)
{
    ModelThumbnailHandler::BeginOrbitDrag();
    ModelThumbnailHandler::AddOrbitPitch(10.0f);
    EXPECT_NEAR(ModelThumbnailHandler::GetOrbitPitchRadians(), PreviewOrbitPitchMaxRadians(), 1e-5f);

    StepSeconds(1.5f);
    EXPECT_NEAR(ModelThumbnailHandler::GetOrbitPitchRadians(), PreviewOrbitPitchMaxRadians(), 1e-5f);

    ModelThumbnailHandler::AddOrbitPitch(-20.0f);
    EXPECT_NEAR(ModelThumbnailHandler::GetOrbitPitchRadians(), PreviewOrbitPitchMinRadians(), 1e-5f);

    StepSeconds(1.5f);
    EXPECT_NEAR(ModelThumbnailHandler::GetOrbitPitchRadians(), PreviewOrbitPitchMinRadians(), 1e-5f);
}

TEST_F(ModelThumbnailOrbitTest, ReleaseDelaysHalfSecondThenGraduallyReturnsToZero)
{
    ModelThumbnailHandler::BeginOrbitDrag();
    ModelThumbnailHandler::AddOrbitPitch(0.5f);
    const float startPitch = ModelThumbnailHandler::GetOrbitPitchRadians();
    ASSERT_NEAR(startPitch, 0.5f, 1e-5f);

    ModelThumbnailHandler::EndOrbitDrag(/*resumeAutoRotateAfterDelay=*/false);

    // Hold during the 0.5s delay.
    StepSeconds(0.25f);
    EXPECT_NEAR(ModelThumbnailHandler::GetOrbitPitchRadians(), startPitch, 1e-5f);
    for (int i = 0; i < 14; ++i) // total = 29 frames ~= 0.483s < 0.5s
        ModelThumbnailHandler::AdvanceOrbitState(kFrameDt);
    EXPECT_NEAR(ModelThumbnailHandler::GetOrbitPitchRadians(), startPitch, 1e-5f);

    // Cross the 0.5s threshold: pitch should begin decreasing gradually (not snap in 1 frame).
    ModelThumbnailHandler::AdvanceOrbitState(kFrameDt); // frame 30 = 0.5s
    ModelThumbnailHandler::AdvanceOrbitState(kFrameDt); // frame 31
    float prev = ModelThumbnailHandler::GetOrbitPitchRadians();
    EXPECT_LT(prev, startPitch);
    EXPECT_GT(prev, startPitch * 0.5f);

    // Monotonic gradual return over subsequent frames.
    for (int i = 0; i < 20; ++i)
    {
        ModelThumbnailHandler::AdvanceOrbitState(kFrameDt);
        const float cur = ModelThumbnailHandler::GetOrbitPitchRadians();
        EXPECT_LE(cur, prev);
        EXPECT_GE(cur, 0.0f);
        prev = cur;
    }

    // Eventually snaps cleanly to exact 0.0f.
    StepSeconds(2.0f);
    EXPECT_FLOAT_EQ(ModelThumbnailHandler::GetOrbitPitchRadians(), 0.0f);
}

TEST_F(ModelThumbnailOrbitTest, RegrabDuringDelayOrReturnCancelsReturn)
{
    ModelThumbnailHandler::BeginOrbitDrag();
    ModelThumbnailHandler::AddOrbitPitch(0.4f);
    ModelThumbnailHandler::EndOrbitDrag(/*resumeAutoRotateAfterDelay=*/false);

    // Regrab during delay.
    StepSeconds(0.2f);
    ModelThumbnailHandler::BeginOrbitDrag();
    StepSeconds(1.0f);
    EXPECT_NEAR(ModelThumbnailHandler::GetOrbitPitchRadians(), 0.4f, 1e-5f);

    // Release again, enter gradual return, then regrab mid-return.
    ModelThumbnailHandler::EndOrbitDrag(/*resumeAutoRotateAfterDelay=*/false);
    StepSeconds(0.65f);
    const float midPitch = ModelThumbnailHandler::GetOrbitPitchRadians();
    ASSERT_LT(midPitch, 0.4f);
    ASSERT_GT(midPitch, 0.0f);

    ModelThumbnailHandler::BeginOrbitDrag();
    StepSeconds(1.0f);
    EXPECT_NEAR(ModelThumbnailHandler::GetOrbitPitchRadians(), midPitch, 1e-5f);

    ModelThumbnailHandler::AddOrbitPitch(-0.1f);
    EXPECT_NEAR(ModelThumbnailHandler::GetOrbitPitchRadians(), midPitch - 0.1f, 1e-5f);
}

TEST_F(ModelThumbnailOrbitTest, VerticalDragReleaseResumesHorizontalRotationAfterHalfSecondDelay)
{
    constexpr float kTargetVel = 0.02f;
    ModelThumbnailHandler::SetRotatePreviewsEnabled(true);
    ModelThumbnailHandler::BeginOrbitDrag();
    ModelThumbnailHandler::AddOrbitPitch(0.35f);
    ModelThumbnailHandler::SetOrbitVelocity(0.0f);
    ModelThumbnailHandler::EndOrbitDrag(/*resumeAutoRotateAfterDelay=*/true, kTargetVel);

    // During the 0.5s delay, horizontal velocity remains stopped.
    for (int i = 0; i < 29; ++i)
        ModelThumbnailHandler::AdvanceOrbitState(kFrameDt);
    EXPECT_FLOAT_EQ(ModelThumbnailHandler::GetOrbitVelocityY(), 0.0f);

    // Past 0.5s, horizontal velocity resumes and gradually eases toward kTargetVel.
    ModelThumbnailHandler::AdvanceOrbitState(kFrameDt);
    const float v1 = ModelThumbnailHandler::GetOrbitVelocityY();
    EXPECT_GT(v1, 0.0f);
    EXPECT_LT(v1, kTargetVel);

    StepSeconds(1.5f);
    EXPECT_NEAR(ModelThumbnailHandler::GetOrbitVelocityY(), kTargetVel, 1e-4f);

    // With click pause active, pitch still returns while horizontal stays paused at 0.
    ModelThumbnailHandler::PauseClickRotation();
    ModelThumbnailHandler::BeginOrbitDrag();
    ModelThumbnailHandler::AddOrbitPitch(0.3f);
    ModelThumbnailHandler::EndOrbitDrag(/*resumeAutoRotateAfterDelay=*/true, kTargetVel);
    StepSeconds(2.0f);
    EXPECT_FLOAT_EQ(ModelThumbnailHandler::GetOrbitPitchRadians(), 0.0f);
    EXPECT_FLOAT_EQ(ModelThumbnailHandler::GetOrbitVelocityY(), 0.0f);

    // With auto-rotate disabled, pitch still returns while horizontal stays 0.
    ModelThumbnailHandler::SetRotatePreviewsEnabled(false);
    ModelThumbnailHandler::BeginOrbitDrag();
    ModelThumbnailHandler::AddOrbitPitch(0.3f);
    ModelThumbnailHandler::EndOrbitDrag(/*resumeAutoRotateAfterDelay=*/true, kTargetVel);
    StepSeconds(2.0f);
    EXPECT_FLOAT_EQ(ModelThumbnailHandler::GetOrbitPitchRadians(), 0.0f);
    EXPECT_FLOAT_EQ(ModelThumbnailHandler::GetOrbitVelocityY(), 0.0f);
}

TEST_F(ModelThumbnailOrbitTest, FocusSwitchResetsPitchWhileSameFocusPreservesIt)
{
    const GUID guidA("11111111-1111-1111-1111-111111111111");
    const GUID guidB("22222222-2222-2222-2222-222222222222");
    ASSERT_FALSE(guidA.IsNull());
    ASSERT_FALSE(guidB.IsNull());

    const std::string nameA = "editor_model_thumb_" + guidA.ToCompactString();
    const std::string nameB = "editor_model_thumb_" + guidB.ToCompactString();

    ModelThumbnailHandler::SetOrbitFocusFromEngineName(nameA);
    ModelThumbnailHandler::BeginOrbitDrag();
    ModelThumbnailHandler::AddOrbitPitch(0.4f);
    EXPECT_NEAR(ModelThumbnailHandler::GetOrbitPitchRadians(), 0.4f, 1e-5f);

    // Re-focusing the same asset preserves active pitch.
    ModelThumbnailHandler::SetOrbitFocusFromEngineName(nameA);
    EXPECT_NEAR(ModelThumbnailHandler::GetOrbitPitchRadians(), 0.4f, 1e-5f);

    // Switching to another asset resets pitch.
    ModelThumbnailHandler::SetOrbitFocusFromEngineName(nameB);
    EXPECT_FLOAT_EQ(ModelThumbnailHandler::GetOrbitPitchRadians(), 0.0f);
}

} // namespace
