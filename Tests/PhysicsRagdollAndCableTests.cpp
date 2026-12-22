#include "Physics/PhysicsWorld.h"

#include <cmath>
#include <memory>
#include <vector>

#include <gtest/gtest.h>

using namespace GameEngine;
using namespace GameEngine::Physics;

namespace
{

class PhysicsRagdollAndCableTests : public ::testing::Test
{
  protected:
    std::unique_ptr<PhysicsWorld> world;

    void SetUp() override
    {
        PhysicsWorldSettings settings;
        settings.numThreads = 1;
        settings.maxBodies = settings.maxBodyPairs = settings.maxContactConstraints = 1024;
        settings.tempAllocatorBytes = 16u * 1024u * 1024u;
        settings.gravity = Vector3{0.0f, -9.81f, 0.0f};
        world = std::make_unique<PhysicsWorld>(settings, nullptr);
        ASSERT_NE(world, nullptr);
    }

    void TearDown() override
    {
        world.reset();
    }
};

TEST_F(PhysicsRagdollAndCableTests, CreateRagdollFallsUnderGravityStaysConnectedAndDrivesPose)
{
    const ShapeHandle capsuleShape = world->CreateShape(ShapeDefinition{CapsuleShapeDef{0.18f, 0.25f}});
    const ShapeHandle headShape = world->CreateShape(ShapeDefinition{SphereShapeDef{0.16f}});
    ASSERT_TRUE(capsuleShape.IsValid());
    ASSERT_TRUE(headShape.IsValid());

    RagdollSettings rs;
    rs.collisionGroupId = 7u;

    RagdollPartDesc pelvis;
    pelvis.name = "Pelvis";
    pelvis.parentIndex = -1;
    pelvis.position = WorldPosition{0.0, 5.0, 0.0};
    pelvis.shape = capsuleShape;
    pelvis.mass = 15.0f;
    rs.parts.push_back(pelvis);

    RagdollPartDesc torso;
    torso.name = "Torso";
    torso.parentIndex = 0;
    torso.position = WorldPosition{0.0, 5.7, 0.0};
    torso.jointAnchorWorld = WorldPosition{0.0, 5.35, 0.0};
    torso.shape = capsuleShape;
    torso.mass = 18.0f;
    rs.parts.push_back(torso);

    RagdollPartDesc head;
    head.name = "Head";
    head.parentIndex = 1;
    head.position = WorldPosition{0.0, 6.25, 0.0};
    head.jointAnchorWorld = WorldPosition{0.0, 6.05, 0.0};
    head.shape = headShape;
    head.mass = 5.0f;
    rs.parts.push_back(head);

    const RagdollHandle ragdoll = world->CreateRagdoll(rs);
    ASSERT_TRUE(ragdoll.IsValid());
    EXPECT_TRUE(world->IsRagdollValid(ragdoll));
    EXPECT_EQ(world->GetRagdollCount(), 1u);

    for (int i = 0; i < 45; ++i)
    {
        world->Step(1.0f / 60.0f);
    }

    std::vector<Transform> transforms;
    ASSERT_TRUE(world->GetRagdollBodyTransforms(ragdoll, transforms));
    ASSERT_EQ(transforms.size(), 3u);

    // Falls under gravity and joints stay intact (head close to torso, torso close to pelvis).
    EXPECT_LT(transforms[0].position.Y, 4.5);
    const float32 pelvisTorsoDist = (transforms[1].position - transforms[0].position).Length();
    const float32 torsoHeadDist = (transforms[2].position - transforms[1].position).Length();
    EXPECT_GT(pelvisTorsoDist, 0.3f);
    EXPECT_LT(pelvisTorsoDist, 1.3f);
    EXPECT_GT(torsoHeadDist, 0.2f);
    EXPECT_LT(torsoHeadDist, 1.1f);

    // Kinematic pose drive toward target height
    RagdollPose targetPose;
    targetPose.rootOffset = WorldPosition{2.0, 6.0, 0.0};
    targetPose.bodyPositions = {{0.0f, 0.0f, 0.0f}, {0.0f, 0.7f, 0.0f}, {0.0f, 1.25f, 0.0f}};
    targetPose.bodyRotations = {Quaternion::Identity(), Quaternion::Identity(), Quaternion::Identity()};
    world->DriveRagdollToPoseKinematics(ragdoll, targetPose, 0.25f);
    world->Step(1.0f / 60.0f);

    std::vector<Transform> drivenTransforms;
    ASSERT_TRUE(world->GetRagdollBodyTransforms(ragdoll, drivenTransforms));
    EXPECT_GT(drivenTransforms[0].position.X, 0.02);

    world->DestroyRagdoll(ragdoll);
    EXPECT_FALSE(world->IsRagdollValid(ragdoll));
    EXPECT_EQ(world->GetRagdollCount(), 0u);
    world->DestroyShape(capsuleShape);
    world->DestroyShape(headShape);
}

TEST_F(PhysicsRagdollAndCableTests, CableChainSagsCleanlyBetweenPinnedAnchors)
{
    CableChainSettings cs;
    cs.anchorStart = WorldPosition{-2.0, 4.0, 0.0};
    cs.anchorEnd   = WorldPosition{ 2.0, 4.0, 0.0};
    cs.linkCount = 7u;
    cs.linkRadius = 0.08f;
    cs.totalMass = 3.5f;
    cs.pinStart = true;
    cs.pinEnd = true;
    cs.slackFactor = 1.08f;

    const CableChainHandle chain = world->CreateCableChain(cs);
    ASSERT_TRUE(chain.IsValid());
    EXPECT_TRUE(world->IsCableChainValid(chain));
    EXPECT_EQ(world->GetCableChainCount(), 1u);

    for (int i = 0; i < 90; ++i)
    {
        world->Step(1.0f / 60.0f);
    }

    std::vector<WorldPosition> pos;
    ASSERT_TRUE(world->GetCableChainPositions(chain, pos));
    ASSERT_EQ(pos.size(), 7u);

    // Endpoints stay pinned at y=4.0, middle links sag smoothly under gravity without diverging.
    EXPECT_NEAR(pos.front().Y, 4.0, 1.0e-3);
    EXPECT_NEAR(pos.back().Y,  4.0, 1.0e-3);
    EXPECT_LT(pos[3].Y, 3.8);
    EXPECT_GT(pos[3].Y, 1.0);
    for (const WorldPosition& p : pos)
    {
        EXPECT_TRUE(std::isfinite(p.X) && std::isfinite(p.Y) && std::isfinite(p.Z));
    }

    world->DestroyCableChain(chain);
    EXPECT_FALSE(world->IsCableChainValid(chain));
    EXPECT_EQ(world->GetCableChainCount(), 0u);
}

TEST_F(PhysicsRagdollAndCableTests, CreateCableChainsMultipleWithWorkerThreadsRemainValid)
{
    PhysicsWorldSettings settings;
    settings.numThreads = 2;
    settings.maxBodies = settings.maxBodyPairs = settings.maxContactConstraints = 1024;
    settings.tempAllocatorBytes = 16u * 1024u * 1024u;
    settings.gravity = Vector3{0.0f, -9.81f, 0.0f};
    PhysicsWorld threadedWorld(settings, nullptr);

    std::vector<CableChainHandle> chains;
    for (int i = 0; i < 8; ++i)
    {
        CableChainSettings cs;
        cs.anchorStart = WorldPosition{static_cast<float64>(i) * 2.0, 4.0, 0.0};
        cs.anchorEnd   = WorldPosition{static_cast<float64>(i) * 2.0 + 1.5, 4.0, 0.0};
        cs.linkCount = 6u;
        cs.linkRadius = 0.06f;
        cs.totalMass = 2.0f;
        cs.pinStart = true;
        cs.pinEnd = true;
        const CableChainHandle h = threadedWorld.CreateCableChain(cs);
        ASSERT_TRUE(h.IsValid());
        chains.push_back(h);
    }

    for (int step = 0; step < 30; ++step)
    {
        threadedWorld.Step(1.0f / 60.0f);
    }

    for (const CableChainHandle h : chains)
    {
        EXPECT_TRUE(threadedWorld.IsCableChainValid(h));
        std::vector<WorldPosition> pos;
        ASSERT_TRUE(threadedWorld.GetCableChainPositions(h, pos));
        EXPECT_EQ(pos.size(), 6u);
        for (const WorldPosition& p : pos)
        {
            EXPECT_TRUE(std::isfinite(p.X) && std::isfinite(p.Y) && std::isfinite(p.Z));
        }
        threadedWorld.DestroyCableChain(h);
    }
    EXPECT_EQ(threadedWorld.GetCableChainCount(), 0u);
}

} // namespace

int main(int argc, char** argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
