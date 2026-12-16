#include "Mathematics/Angle.h"
#include "Physics/PhysicsWorld.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <stdexcept>
#include <vector>

#include <gtest/gtest.h>

using namespace GameEngine;
using namespace GameEngine::Physics;

namespace
{
class PhysicsConstraintTests : public ::testing::Test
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
    }

    BodyHandle DynamicBox(const WorldPosition& pos,
                          const Vector3& halfExtents = Vector3{0.5f, 0.5f, 0.5f},
                          float32 mass = 1.0f,
                          CollisionLayer layer = Layers::Dynamic)
    {
        BoxShapeDef box;
        box.halfExtents = halfExtents;
        BodySettings settings;
        settings.shape = world->CreateShape(box);
        if (!settings.shape.IsValid())
            throw std::runtime_error("box shape creation failed");
        settings.position = pos;
        settings.motionType = MotionType::Dynamic;
        settings.layer = layer;
        settings.mass = mass;
        settings.allowSleep = false;
        settings.linearDamping = 0.05f;
        settings.angularDamping = 0.05f;
        const BodyHandle body = world->CreateBody(settings);
        if (!body.IsValid())
            throw std::runtime_error("dynamic body creation failed");
        return body;
    }

    BodyHandle StaticBox(const WorldPosition& pos,
                         const Vector3& halfExtents = Vector3{0.5f, 0.5f, 0.5f})
    {
        BoxShapeDef box;
        box.halfExtents = halfExtents;
        BodySettings settings;
        settings.shape = world->CreateShape(box);
        if (!settings.shape.IsValid())
            throw std::runtime_error("static box shape creation failed");
        settings.position = pos;
        settings.motionType = MotionType::Static;
        settings.layer = Layers::Static;
        const BodyHandle body = world->CreateBody(settings);
        if (!body.IsValid())
            throw std::runtime_error("static body creation failed");
        return body;
    }

    void StepFrames(int frames, float32 dt = 1.0f / 60.0f)
    {
        for (int i = 0; i < frames; ++i)
            world->Step(dt, 1);
    }
};

TEST_F(PhysicsConstraintTests, DistanceConstraintKeepsTwoBodiesWithinBoundsAndSupportsWorldAnchor)
{
    const BodyHandle bob = DynamicBox(WorldPosition{3.0, 10.0, 0.0});
    DistanceConstraintSettings worldAnchor;
    worldAnchor.bodyA = bob;
    worldAnchor.bodyB = {};
    worldAnchor.anchorA = WorldPosition{3.0, 10.0, 0.0};
    worldAnchor.anchorB = WorldPosition{0.0, 10.0, 0.0};
    worldAnchor.minDistance = 2.0f;
    worldAnchor.maxDistance = 3.0f;

    const ConstraintHandle c1 = world->CreateConstraint(worldAnchor);
    ASSERT_TRUE(c1.IsValid());
    EXPECT_TRUE(world->IsConstraintValid(c1));
    EXPECT_EQ(world->GetConstraintCount(), 1u);

    StepFrames(60);

    const WorldPosition p1 = world->GetBodyTransform(bob).position;
    const float32 dist1 = (p1 - WorldPosition{0.0, 10.0, 0.0}).Length();
    EXPECT_GE(dist1, 1.9f);
    EXPECT_LE(dist1, 3.1f);
    EXPECT_LT(p1.Y, 9.5);

    const BodyHandle a = DynamicBox(WorldPosition{0.0, 20.0, 0.0});
    const BodyHandle b = DynamicBox(WorldPosition{2.5, 20.0, 0.0});
    DistanceConstraintSettings twoBody;
    twoBody.bodyA = a;
    twoBody.bodyB = b;
    twoBody.anchorA = WorldPosition{0.0, 20.0, 0.0};
    twoBody.anchorB = WorldPosition{2.5, 20.0, 0.0};

    const ConstraintHandle c2 = world->CreateConstraint(twoBody);
    ASSERT_TRUE(c2.IsValid());
    EXPECT_EQ(world->GetConstraintCount(), 2u);

    world->AddImpulse(b, Vector3{10.0f, 0.0f, 0.0f});
    StepFrames(45);

    const float32 dist2 = (world->GetBodyTransform(b).position - world->GetBodyTransform(a).position).Length();
    EXPECT_NEAR(dist2, 2.5f, 0.15f);
}

TEST_F(PhysicsConstraintTests, DistanceConstraintSpringDampsStretch)
{
    const BodyHandle bob = DynamicBox(WorldPosition{0.0, 8.0, 0.0}, Vector3{0.5f, 0.5f, 0.5f}, 2.0f);
    DistanceConstraintSettings spring;
    spring.bodyA = bob;
    spring.anchorA = WorldPosition{0.0, 8.0, 0.0};
    spring.anchorB = WorldPosition{0.0, 10.0, 0.0};
    spring.minDistance = 2.0f;
    spring.maxDistance = 2.0f;
    spring.limitsSpring = {ConstraintSpringMode::FrequencyAndDamping, 1.5f, 0.5f};

    const ConstraintHandle c = world->CreateConstraint(spring);
    ASSERT_TRUE(c.IsValid());

    StepFrames(60);

    const float32 dist = (world->GetBodyTransform(bob).position - WorldPosition{0.0, 10.0, 0.0}).Length();
    EXPECT_GT(dist, 2.05f);
    EXPECT_LT(dist, 3.5f);
    EXPECT_NE(world->GetConstraintLinearImpulse(c).x, 0.0f);
}

TEST_F(PhysicsConstraintTests, FixedConstraintLocksRelativePoseBetweenDynamicBodiesAndWorld)
{
    const BodyHandle worldFixed = DynamicBox(WorldPosition{0.0, 5.0, 0.0});
    FixedConstraintSettings lockToWorld;
    lockToWorld.bodyA = worldFixed;
    lockToWorld.autoDetectPoint = true;
    const ConstraintHandle cWorld = world->CreateConstraint(lockToWorld);
    ASSERT_TRUE(cWorld.IsValid());

    StepFrames(60);
    const Transform tWorld = world->GetBodyTransform(worldFixed);
    EXPECT_NEAR(tWorld.position.X, 0.0, 0.02);
    EXPECT_NEAR(tWorld.position.Y, 5.0, 0.02);
    EXPECT_NEAR(tWorld.position.Z, 0.0, 0.02);

    const BodyHandle a = DynamicBox(WorldPosition{5.0, 5.0, 0.0});
    const BodyHandle b = DynamicBox(WorldPosition{7.0, 5.0, 0.0});
    FixedConstraintSettings pairLock;
    pairLock.bodyA = a;
    pairLock.bodyB = b;
    pairLock.autoDetectPoint = true;
    const ConstraintHandle cPair = world->CreateConstraint(pairLock);
    ASSERT_TRUE(cPair.IsValid());

    world->AddImpulse(a, Vector3{0.0f, 12.0f, 0.0f});
    StepFrames(30);

    const float32 separation = (world->GetBodyTransform(b).position - world->GetBodyTransform(a).position).Length();
    EXPECT_NEAR(separation, 2.0f, 0.05f);
}

TEST_F(PhysicsConstraintTests, PointConstraintMaintainsPivotWhileAllowingFreeRotation)
{
    const BodyHandle bob = DynamicBox(WorldPosition{2.0, 5.0, 0.0});
    PointConstraintSettings pt;
    pt.bodyA = bob;
    pt.anchorA = WorldPosition{0.0, 5.0, 0.0};
    pt.anchorB = WorldPosition{0.0, 5.0, 0.0};

    const ConstraintHandle c = world->CreateConstraint(pt);
    ASSERT_TRUE(c.IsValid());

    StepFrames(40);

    const Transform t = world->GetBodyTransform(bob);
    const float32 radius = (t.position - WorldPosition{0.0, 5.0, 0.0}).Length();
    EXPECT_NEAR(radius, 2.0f, 0.05f);
    EXPECT_LT(t.position.Y, 4.5);
    EXPECT_GT(world->GetConstraintLinearImpulse(c).Length(), 0.0f);
}

TEST_F(PhysicsConstraintTests, HingeConstraintRespectsAngularLimits)
{
    const BodyHandle arm = DynamicBox(WorldPosition{1.0, 5.0, 0.0});
    HingeConstraintSettings hinge;
    hinge.bodyA = arm;
    hinge.anchorA = WorldPosition{0.0, 5.0, 0.0};
    hinge.anchorB = WorldPosition{0.0, 5.0, 0.0};
    hinge.hingeAxisA = Vector3{0.0f, 0.0f, 1.0f};
    hinge.normalAxisA = Vector3{1.0f, 0.0f, 0.0f};
    hinge.hingeAxisB = Vector3{0.0f, 0.0f, 1.0f};
    hinge.normalAxisB = Vector3{1.0f, 0.0f, 0.0f};
    hinge.limitsMin = -0.5f;
    hinge.limitsMax = 0.5f;

    const ConstraintHandle c = world->CreateConstraint(hinge);
    ASSERT_TRUE(c.IsValid());

    StepFrames(60);

    const float32 angle = world->GetHingeCurrentAngle(c);
    EXPECT_GE(angle, -0.55f);
    EXPECT_LE(angle, 0.55f);
    EXPECT_GT(std::abs(angle), 0.25f);
}

TEST_F(PhysicsConstraintTests, HingeConstraintVelocityAndPositionMotorsDriveAngle)
{
    const BodyHandle arm = DynamicBox(WorldPosition{1.0, 5.0, 0.0});
    HingeConstraintSettings hinge;
    hinge.bodyA = arm;
    hinge.anchorA = WorldPosition{0.0, 5.0, 0.0};
    hinge.anchorB = WorldPosition{0.0, 5.0, 0.0};
    hinge.hingeAxisA = Vector3{0.0f, 0.0f, 1.0f};
    hinge.normalAxisA = Vector3{1.0f, 0.0f, 0.0f};
    hinge.hingeAxisB = Vector3{0.0f, 0.0f, 1.0f};
    hinge.normalAxisB = Vector3{1.0f, 0.0f, 0.0f};
    hinge.limitsMin = -2.0f;
    hinge.limitsMax = 2.0f;
    hinge.motor.spring = {ConstraintSpringMode::FrequencyAndDamping, 10.0f, 1.0f};

    const ConstraintHandle c = world->CreateConstraint(hinge);
    ASSERT_TRUE(c.IsValid());

    world->SetHingeMotor(c, ConstraintMotorState::Velocity, 2.0f);
    StepFrames(30);
    EXPECT_GT(std::abs(world->GetHingeCurrentAngle(c)), 0.3f);

    world->SetHingeMotor(c, ConstraintMotorState::Position, 0.8f);
    StepFrames(90);
    EXPECT_NEAR(world->GetHingeCurrentAngle(c), 0.8f, 0.08f);
}

TEST_F(PhysicsConstraintTests, SliderConstraintRespectsLinearLimitsAndMotorsDrivePosition)
{
    const BodyHandle carriage = DynamicBox(WorldPosition{0.0, 5.0, 0.0});
    SliderConstraintSettings slider;
    slider.bodyA = carriage;
    slider.anchorA = WorldPosition{0.0, 5.0, 0.0};
    slider.anchorB = WorldPosition{0.0, 5.0, 0.0};
    slider.sliderAxisA = Vector3{1.0f, 0.0f, 0.0f};
    slider.normalAxisA = Vector3{0.0f, 1.0f, 0.0f};
    slider.sliderAxisB = Vector3{1.0f, 0.0f, 0.0f};
    slider.normalAxisB = Vector3{0.0f, 1.0f, 0.0f};
    slider.limitsMin = -1.0f;
    slider.limitsMax = 1.5f;
    slider.motor.spring = {ConstraintSpringMode::FrequencyAndDamping, 10.0f, 1.0f};

    const ConstraintHandle c = world->CreateConstraint(slider);
    ASSERT_TRUE(c.IsValid());

    world->AddImpulse(carriage, Vector3{30.0f, 0.0f, 0.0f});
    StepFrames(45);
    EXPECT_LE(world->GetSliderCurrentPosition(c), 1.55f);
    EXPECT_NEAR(world->GetBodyTransform(carriage).position.Y, 5.0, 0.05);

    world->SetSliderMotor(c, ConstraintMotorState::Position, -0.75f);
    StepFrames(90);
    EXPECT_NEAR(world->GetSliderCurrentPosition(c), -0.75f, 0.08f);
}

TEST_F(PhysicsConstraintTests, ConeConstraintBoundsSwingAngle)
{
    const BodyHandle pendulum = DynamicBox(WorldPosition{2.0, 5.0, 0.0});
    ConeConstraintSettings cone;
    cone.bodyA = pendulum;
    cone.anchorA = WorldPosition{0.0, 5.0, 0.0};
    cone.anchorB = WorldPosition{0.0, 5.0, 0.0};
    cone.twistAxisA = Vector3{1.0f, 0.0f, 0.0f};
    cone.twistAxisB = Vector3{1.0f, 0.0f, 0.0f};
    cone.halfConeAngle = 0.35f;

    const ConstraintHandle c = world->CreateConstraint(cone);
    ASSERT_TRUE(c.IsValid());

    StepFrames(60);

    const Vector3 offset = (world->GetBodyTransform(pendulum).position - WorldPosition{0.0, 5.0, 0.0}).Normalize();
    const float32 cosAngle = std::clamp(Vector3::Dot(offset, Vector3{1.0f, 0.0f, 0.0f}), -1.0f, 1.0f);
    const float32 swingAngle = std::acos(cosAngle);
    EXPECT_LE(swingAngle, 0.40f);
}

TEST_F(PhysicsConstraintTests, SwingTwistConstraintEnforcesLimitsAndDrivesMotor)
{
    const BodyHandle limb = DynamicBox(WorldPosition{2.0, 5.0, 0.0});
    SwingTwistConstraintSettings st;
    st.bodyA = limb;
    st.anchorA = WorldPosition{0.0, 5.0, 0.0};
    st.anchorB = WorldPosition{0.0, 5.0, 0.0};
    st.twistAxisA = Vector3{1.0f, 0.0f, 0.0f};
    st.planeAxisA = Vector3{0.0f, 1.0f, 0.0f};
    st.twistAxisB = Vector3{1.0f, 0.0f, 0.0f};
    st.planeAxisB = Vector3{0.0f, 1.0f, 0.0f};
    st.normalHalfConeAngle = 0.35f;
    st.planeHalfConeAngle = 0.35f;
    st.twistMinAngle = -0.4f;
    st.twistMaxAngle = 0.4f;
    st.swingMotor.spring = {ConstraintSpringMode::FrequencyAndDamping, 10.0f, 1.0f};
    st.twistMotor.spring = {ConstraintSpringMode::FrequencyAndDamping, 10.0f, 1.0f};

    const ConstraintHandle c = world->CreateConstraint(st);
    ASSERT_TRUE(c.IsValid());

    StepFrames(60);
    const Vector3 offset = (world->GetBodyTransform(limb).position - WorldPosition{0.0, 5.0, 0.0}).Normalize();
    const float32 swingAngle = std::acos(std::clamp(Vector3::Dot(offset, Vector3{1.0f, 0.0f, 0.0f}), -1.0f, 1.0f));
    EXPECT_LE(swingAngle, 0.42f);

    const Quaternion targetRot = Quaternion::FromAxisAngle(Vector3{0.0f, 0.0f, 1.0f}, 0.2f);
    world->SetSwingTwistMotor(c,
                              ConstraintMotorState::Position,
                              ConstraintMotorState::Position,
                              Vector3{},
                              targetRot);
    StepFrames(90);

    const Quaternion actualRot = world->GetBodyTransform(limb).rotation;
    const float32 dot = std::abs(glm::dot(actualRot.GetGLM(), targetRot.GetGLM()));
    EXPECT_GT(dot, 0.98f);
}

TEST_F(PhysicsConstraintTests, SixDOFConstraintLocksSelectedAxesAndDrivesPDMotors)
{
    const BodyHandle anchor = StaticBox(WorldPosition{0.0, 5.0, 0.0});
    const BodyHandle sliderBody = DynamicBox(WorldPosition{0.0, 5.0, 0.0});
    SixDOFConstraintSettings sd;
    sd.bodyA = anchor;
    sd.bodyB = sliderBody;
    sd.anchorA = WorldPosition{0.0, 5.0, 0.0};
    sd.anchorB = WorldPosition{0.0, 5.0, 0.0};
    sd.SetLimitedAxis(ConstraintAxis::TranslationX, -2.0f, 2.0f);
    sd.MakeFixedAxis(ConstraintAxis::TranslationY);
    sd.MakeFixedAxis(ConstraintAxis::TranslationZ);
    sd.MakeFixedAxis(ConstraintAxis::RotationX);
    sd.MakeFixedAxis(ConstraintAxis::RotationY);
    sd.MakeFixedAxis(ConstraintAxis::RotationZ);
    sd.motor[static_cast<uint8>(ConstraintAxis::TranslationX)].spring =
        {ConstraintSpringMode::FrequencyAndDamping, 10.0f, 1.0f};

    const ConstraintHandle c = world->CreateConstraint(sd);
    ASSERT_TRUE(c.IsValid());

    world->AddImpulse(sliderBody, Vector3{8.0f, 15.0f, 15.0f});
    StepFrames(45);

    const WorldPosition afterImpulse = world->GetBodyTransform(sliderBody).position;
    EXPECT_NEAR(afterImpulse.Y, 5.0, 0.05);
    EXPECT_NEAR(afterImpulse.Z, 0.0, 0.05);
    EXPECT_GE(afterImpulse.X, -2.05);
    EXPECT_LE(afterImpulse.X, 2.05);

    world->SetSixDOFMotor(c, ConstraintAxis::TranslationX, ConstraintMotorState::Position);
    world->SetSixDOFTargetPose(c, Vector3{1.2f, 0.0f, 0.0f}, Quaternion::Identity());
    StepFrames(90);

    const WorldPosition settled = world->GetBodyTransform(sliderBody).position;
    EXPECT_NEAR(settled.X, 1.2, 0.08);
    EXPECT_NEAR(settled.Y, 5.0, 0.05);
}

TEST_F(PhysicsConstraintTests, EnableCollisionFlagControlsContactsBetweenConstrainedBodies)
{
    const BodyHandle floor = StaticBox(WorldPosition{0.0, -0.5, 0.0}, Vector3{20.0f, 0.5f, 20.0f});
    ASSERT_TRUE(floor.IsValid());

    // Two unit-cube boxes overlapping along X (0.6 m center separation < 1.0 m sum of half-extents).
    const BodyHandle a1 = DynamicBox(WorldPosition{0.0, 0.5, 0.0});
    const BodyHandle b1 = DynamicBox(WorldPosition{0.6, 0.5, 0.0});
    DistanceConstraintSettings noCollide;
    noCollide.bodyA = a1;
    noCollide.bodyB = b1;
    noCollide.anchorA = WorldPosition{0.0, 0.5, 0.0};
    noCollide.anchorB = WorldPosition{0.6, 0.5, 0.0};
    noCollide.minDistance = 0.0f;
    noCollide.maxDistance = 0.6f;
    noCollide.enableCollision = false;

    const ConstraintHandle cNoCollide = world->CreateConstraint(noCollide);
    ASSERT_TRUE(cNoCollide.IsValid());
    StepFrames(30);
    const float32 distNoCollide = (world->GetBodyTransform(b1).position - world->GetBodyTransform(a1).position).Length();
    EXPECT_LT(distNoCollide, 0.7f);

    const BodyHandle a2 = DynamicBox(WorldPosition{5.0, 0.5, 0.0});
    const BodyHandle b2 = DynamicBox(WorldPosition{5.6, 0.5, 0.0});
    DistanceConstraintSettings withCollide = noCollide;
    withCollide.bodyA = a2;
    withCollide.bodyB = b2;
    withCollide.anchorA = WorldPosition{5.0, 0.5, 0.0};
    withCollide.anchorB = WorldPosition{5.6, 0.5, 0.0};
    withCollide.maxDistance = 2.0f;
    withCollide.enableCollision = true;

    const ConstraintHandle cCollide = world->CreateConstraint(withCollide);
    ASSERT_TRUE(cCollide.IsValid());
    StepFrames(30);
    const float32 distWithCollide = (world->GetBodyTransform(b2).position - world->GetBodyTransform(a2).position).Length();
    EXPECT_GE(distWithCollide, 0.95f);
}

TEST_F(PhysicsConstraintTests, DisableAndReenableConstraintTogglesEnforcement)
{
    const BodyHandle box = DynamicBox(WorldPosition{0.0, 10.0, 0.0});
    FixedConstraintSettings lock;
    lock.bodyA = box;
    lock.autoDetectPoint = true;

    const ConstraintHandle c = world->CreateConstraint(lock);
    ASSERT_TRUE(c.IsValid());
    EXPECT_TRUE(world->IsConstraintEnabled(c));

    world->SetConstraintEnabled(c, false);
    EXPECT_FALSE(world->IsConstraintEnabled(c));
    StepFrames(30);

    const double fallenY = world->GetBodyTransform(box).position.Y;
    EXPECT_LT(fallenY, 9.0);

    world->SetBodyTransform(box, Transform{WorldPosition{0.0, 10.0, 0.0}, Quaternion::Identity()}, ActivationMode::Activate);
    world->SetLinearVelocity(box, Vector3{});
    world->SetConstraintEnabled(c, true);
    EXPECT_TRUE(world->IsConstraintEnabled(c));
    StepFrames(30);

    EXPECT_NEAR(world->GetBodyTransform(box).position.Y, 10.0, 0.05);
}

TEST_F(PhysicsConstraintTests, DestroyAttachedBodyAutoCleansConstraintWithoutUseAfterFree)
{
    const BodyHandle a = DynamicBox(WorldPosition{0.0, 5.0, 0.0});
    const BodyHandle b = DynamicBox(WorldPosition{1.5, 5.0, 0.0});
    PointConstraintSettings pt;
    pt.bodyA = a;
    pt.bodyB = b;
    pt.anchorA = WorldPosition{0.75, 5.0, 0.0};
    pt.anchorB = WorldPosition{0.75, 5.0, 0.0};

    const ConstraintHandle c = world->CreateConstraint(pt);
    ASSERT_TRUE(c.IsValid());
    EXPECT_EQ(world->GetConstraintCount(), 1u);

    StepFrames(5);
    world->DestroyBody(a);

    EXPECT_FALSE(world->IsBodyValid(a));
    EXPECT_FALSE(world->IsConstraintValid(c));
    EXPECT_EQ(world->GetConstraintCount(), 0u);

    // Surviving body simulates freely without referencing the destroyed body/constraint.
    const double yBefore = world->GetBodyTransform(b).position.Y;
    StepFrames(20);
    EXPECT_LT(world->GetBodyTransform(b).position.Y, yBefore - 0.3);
}

TEST_F(PhysicsConstraintTests, InvalidConstraintInputsReturnInvalidHandle)
{
    const BodyHandle a = DynamicBox(WorldPosition{0.0, 5.0, 0.0});

    // Invalid bodyA
    {
        PointConstraintSettings s;
        s.bodyA = BodyHandle{};
        EXPECT_FALSE(world->CreateConstraint(s).IsValid());
    }
    // Same bodyA == bodyB
    {
        PointConstraintSettings s;
        s.bodyA = a;
        s.bodyB = a;
        EXPECT_FALSE(world->CreateConstraint(s).IsValid());
    }
    // Zero-length axis
    {
        HingeConstraintSettings s;
        s.bodyA = a;
        s.hingeAxisA = Vector3{};
        EXPECT_FALSE(world->CreateConstraint(s).IsValid());
    }
    // Inverted hinge limits
    {
        HingeConstraintSettings s;
        s.bodyA = a;
        s.limitsMin = 0.5f;
        s.limitsMax = -0.5f;
        EXPECT_FALSE(world->CreateConstraint(s).IsValid());
    }
    // Negative half cone angle
    {
        ConeConstraintSettings s;
        s.bodyA = a;
        s.halfConeAngle = -0.1f;
        EXPECT_FALSE(world->CreateConstraint(s).IsValid());
    }

    EXPECT_EQ(world->GetConstraintCount(), 0u);
}

} // namespace

int main(int argc, char** argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
