#include <gtest/gtest.h>

#include "Animation/AnimationPose.h"
#include "Animation/RbfPoseDriver.h"
#include "Mathematics/Angle.h"

#include <vector>

using namespace GameEngine::Animation;
using GameEngine::Mathematics::Quaternion;
using GameEngine::Mathematics::ToRadians;
using GameEngine::Mathematics::Vector3;

TEST(RbfPoseDriverTests, ReproducesTrainingSamplesAcrossAllKernels)
{
    const std::vector<RbfPoseSample> samples = {
        {{0.0f, 0.0f}, {1.0f, 0.0f}},
        {{1.0f, 0.0f}, {0.0f, 1.0f}},
        {{0.0f, 1.0f}, {0.5f, 0.5f}},
        {{1.0f, 1.0f}, {0.2f, 0.8f}},
    };

    for (RbfKernel kernel : {RbfKernel::Gaussian, RbfKernel::ThinPlateSpline, RbfKernel::Linear})
    {
        RbfSolverConfig config{};
        config.Kernel = kernel;
        config.Radius = 0.8f;
        config.Regularization = 1e-6f;

        RbfPoseDriver driver;
        ASSERT_TRUE(driver.Build(samples, config));

        std::vector<float> output;
        for (const RbfPoseSample& sample : samples)
        {
            ASSERT_TRUE(driver.SolvePose(sample.Input, output));
            ASSERT_EQ(output.size(), 2u);
            EXPECT_NEAR(output[0], sample.OutputWeights[0], 0.01f);
            EXPECT_NEAR(output[1], sample.OutputWeights[1], 0.01f);
        }
    }
}

TEST(RbfPoseDriverTests, ThinPlateSplineReproducesAffineAtUnitDistance)
{
    // Distance between samples is exactly 1.0 where r^2 * ln(r) == 0; polynomial tail must keep it exact.
    const std::vector<RbfPoseSample> samples = {
        {{0.0f}, {0.0f}},
        {{1.0f}, {1.0f}},
    };

    RbfSolverConfig config{};
    config.Kernel = RbfKernel::ThinPlateSpline;
    config.Regularization = 1e-6f;

    RbfPoseDriver driver;
    ASSERT_TRUE(driver.Build(samples, config));

    std::vector<float> out;
    ASSERT_TRUE(driver.SolvePose(std::vector<float>{0.5f}, out));
    ASSERT_EQ(out.size(), 1u);
    EXPECT_NEAR(out[0], 0.5f, 0.01f);
}

TEST(RbfPoseDriverTests, CanonicalizesQuaternionsAndAppliesCorrectiveBones)
{
    const Quaternion qPos = Quaternion::FromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), ToRadians(45.0f));
    const glm::quat& g = qPos.GetGLM();
    const Quaternion qNeg(-g.w, -g.x, -g.y, -g.z);

    std::vector<float> fPos;
    std::vector<float> fNeg;
    RbfPoseDriver::AppendQuaternionFeatures(qPos, fPos);
    RbfPoseDriver::AppendQuaternionFeatures(qNeg, fNeg);
    ASSERT_EQ(fPos.size(), 4u);
    for (size_t i = 0u; i < 4u; ++i)
        EXPECT_NEAR(fPos[i], fNeg[i], 1e-6f);

    AnimationPose pose;
    pose.Resize(2u);
    const float weights[1] = {0.5f};
    const RbfCorrectiveBone corrective{1u, 0u, Vector3(0.0f, 0.2f, 0.0f),
                                       Quaternion::FromAxisAngle(Vector3(0.0f, 0.0f, 1.0f), ToRadians(60.0f)),
                                       Vector3(0.4f, 0.0f, 0.0f)};
    RbfPoseDriver::ApplyCorrectiveBones(pose, weights, std::span(&corrective, 1u));
    EXPECT_NEAR(pose.Positions[1].y, 0.1f, 1e-5f);
    EXPECT_NEAR(pose.Scales[1].x, 1.2f, 1e-5f);
}
