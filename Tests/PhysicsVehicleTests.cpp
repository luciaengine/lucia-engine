#include "Physics/PhysicsWorld.h"

#include <cmath>
#include <memory>
#include <stdexcept>
#include <vector>

#include <gtest/gtest.h>

using namespace GameEngine;
using namespace GameEngine::Physics;

namespace
{
class PhysicsVehicleTests : public ::testing::Test
{
protected:
    std::unique_ptr<PhysicsWorld> world;
    BodyHandle floor{};

    void SetUp() override
    {
        PhysicsWorldSettings settings;
        settings.numThreads = 1;
        settings.maxBodies = settings.maxBodyPairs = settings.maxContactConstraints = 1024;
        settings.tempAllocatorBytes = 16u * 1024u * 1024u;
        settings.gravity = Vector3{0.0f, -9.81f, 0.0f};
        world = std::make_unique<PhysicsWorld>(settings, nullptr);

        BoxShapeDef floorBox;
        floorBox.halfExtents = Vector3{200.0f, 1.0f, 200.0f};
        BodySettings floorSettings;
        floorSettings.shape = world->CreateShape(floorBox);
        floorSettings.position = WorldPosition{0.0, -1.0, 0.0};
        floorSettings.motionType = MotionType::Static;
        floorSettings.layer = Layers::Static;
        floorSettings.friction = 1.0f;
        floor = world->CreateBody(floorSettings);
        if (!floor.IsValid())
            throw std::runtime_error("floor creation failed");
    }

    BodyHandle CreateChassis(const WorldPosition& pos = WorldPosition{0.0, 1.0, 0.0})
    {
        BoxShapeDef box;
        box.halfExtents = Vector3{0.9f, 0.3f, 2.0f};
        BodySettings settings;
        settings.shape = world->CreateShape(box);
        if (!settings.shape.IsValid())
            throw std::runtime_error("chassis shape creation failed");
        settings.position = pos;
        settings.motionType = MotionType::Dynamic;
        settings.layer = Layers::Dynamic;
        settings.mass = 1200.0f;
        settings.allowSleep = false;
        const BodyHandle body = world->CreateBody(settings);
        if (!body.IsValid())
            throw std::runtime_error("chassis creation failed");
        return body;
    }

    VehicleSettings MakeFourWheelSettings(BodyHandle chassis) const
    {
        VehicleSettings vs;
        vs.chassisBody = chassis;
        vs.wheelCastLayer = Layers::Dynamic;
        vs.engine.maxTorque = 800.0f;

        auto makeWheel = [](const Vector3& pos, float32 steerRad)
        {
            WheelSettings w;
            w.position = pos;
            w.suspensionMinLength = 0.2f;
            w.suspensionMaxLength = 0.5f;
            w.suspensionFrequency = 2.0f;
            w.suspensionDamping = 0.7f;
            w.radius = 0.35f;
            w.width = 0.22f;
            w.maxSteerAngleRadians = steerRad;
            return w;
        };

        vs.wheels = {
            makeWheel(Vector3{-0.85f, -0.1f, 1.3f}, 0.55f),  // Front Left
            makeWheel(Vector3{0.85f, -0.1f, 1.3f}, 0.55f),   // Front Right
            makeWheel(Vector3{-0.85f, -0.1f, -1.3f}, 0.0f),  // Rear Left
            makeWheel(Vector3{0.85f, -0.1f, -1.3f}, 0.0f),   // Rear Right
        };

        VehicleDifferentialSettings rearDiff;
        rearDiff.leftWheel = 2;
        rearDiff.rightWheel = 3;
        vs.differentials.push_back(rearDiff);

        VehicleAntiRollBarSettings frontBar{0, 1, 1000.0f};
        VehicleAntiRollBarSettings rearBar{2, 3, 1000.0f};
        vs.antiRollBars = {frontBar, rearBar};
        return vs;
    }

    void StepFrames(int frames, float32 dt = 1.0f / 60.0f)
    {
        for (int i = 0; i < frames; ++i)
            world->Step(dt, 1);
    }
};

TEST_F(PhysicsVehicleTests, VehicleAcceleratesForwardUnderThrottle)
{
    const BodyHandle chassis = CreateChassis();
    const VehicleHandle vehicle = world->CreateVehicle(MakeFourWheelSettings(chassis));
    ASSERT_TRUE(vehicle.IsValid());
    EXPECT_TRUE(world->IsVehicleValid(vehicle));
    EXPECT_EQ(world->GetVehicleCount(), 1u);

    StepFrames(30); // Settle on ground
    const double zBefore = world->GetBodyTransform(chassis).position.Z;

    world->SetVehicleInput(vehicle, VehicleInput{1.0f, 0.0f, 0.0f, 0.0f});
    StepFrames(90);

    const double zAfter = world->GetBodyTransform(chassis).position.Z;
    EXPECT_GT(zAfter - zBefore, 2.0);

    const VehicleState state = world->GetVehicleState(vehicle);
    EXPECT_EQ(state.wheelCount, 4u);
    EXPECT_GT(state.engineRPM, 900.0f);
    EXPECT_GE(state.currentGear, 1);
}

TEST_F(PhysicsVehicleTests, VehicleSteersHeadingWhenSteeringApplied)
{
    const BodyHandle chassis = CreateChassis();
    const VehicleHandle vehicle = world->CreateVehicle(MakeFourWheelSettings(chassis));
    ASSERT_TRUE(vehicle.IsValid());

    StepFrames(30);
    world->SetVehicleInput(vehicle, VehicleInput{0.8f, 0.7f, 0.0f, 0.0f});
    StepFrames(120);

    const Transform t = world->GetBodyTransform(chassis);
    const Vector3 forward = t.rotation.Rotate(Vector3{0.0f, 0.0f, 1.0f}).Normalize();
    EXPECT_GT(std::abs(forward.x), 0.1f);
    EXPECT_GT(std::abs(t.position.X), 0.5);
    EXPECT_GT(std::abs(world->GetWheelState(vehicle, 0).steerAngle), 0.2f);
}

TEST_F(PhysicsVehicleTests, VehicleBrakesToStop)
{
    const BodyHandle chassis = CreateChassis();
    const VehicleHandle vehicle = world->CreateVehicle(MakeFourWheelSettings(chassis));
    ASSERT_TRUE(vehicle.IsValid());

    StepFrames(30);
    world->SetVehicleInput(vehicle, VehicleInput{1.0f, 0.0f, 0.0f, 0.0f});
    StepFrames(60);
    const float32 speedDriving = world->GetLinearVelocity(chassis).Length();
    ASSERT_GT(speedDriving, 2.0f);

    world->SetVehicleInput(vehicle, VehicleInput{0.0f, 0.0f, 1.0f, 1.0f});
    StepFrames(90);
    const float32 speedBraked = world->GetLinearVelocity(chassis).Length();
    EXPECT_LT(speedBraked, 0.5f);
}

TEST_F(PhysicsVehicleTests, WheelStatesReportGroundContactAndSuspensionCompression)
{
    const BodyHandle chassis = CreateChassis();
    const VehicleHandle vehicle = world->CreateVehicle(MakeFourWheelSettings(chassis));
    ASSERT_TRUE(vehicle.IsValid());

    StepFrames(45);

    for (uint32 i = 0; i < 4; ++i)
    {
        const WheelState ws = world->GetWheelState(vehicle, i);
        EXPECT_TRUE(ws.hasContact);
        EXPECT_NEAR(ws.contactPosition.Y, 0.0, 0.05);
        EXPECT_GT(ws.contactNormal.y, 0.95f);
        EXPECT_GE(ws.suspensionLength, 0.18f);
        EXPECT_LE(ws.suspensionLength, 0.52f);

        const Transform wt = world->GetWheelWorldTransform(vehicle, i);
        EXPECT_NEAR(wt.position.Y, 0.35, 0.15);
    }
}

TEST_F(PhysicsVehicleTests, DestroyChassisAutoCleansVehicleWithoutCrash)
{
    const BodyHandle chassis = CreateChassis();
    const VehicleHandle vehicle = world->CreateVehicle(MakeFourWheelSettings(chassis));
    ASSERT_TRUE(vehicle.IsValid());
    EXPECT_EQ(world->GetVehicleCount(), 1u);

    StepFrames(10);
    world->DestroyBody(chassis);

    EXPECT_FALSE(world->IsBodyValid(chassis));
    EXPECT_FALSE(world->IsVehicleValid(vehicle));
    EXPECT_EQ(world->GetVehicleCount(), 0u);
    StepFrames(10);
}

TEST_F(PhysicsVehicleTests, InvalidVehicleSettingsRejected)
{
    const BodyHandle chassis = CreateChassis();

    // Missing chassis
    {
        VehicleSettings vs = MakeFourWheelSettings(BodyHandle{});
        EXPECT_FALSE(world->CreateVehicle(vs).IsValid());
    }
    // Empty wheels
    {
        VehicleSettings vs = MakeFourWheelSettings(chassis);
        vs.wheels.clear();
        EXPECT_FALSE(world->CreateVehicle(vs).IsValid());
    }
    // Out-of-bounds differential wheel index
    {
        VehicleSettings vs = MakeFourWheelSettings(chassis);
        vs.differentials[0].rightWheel = 99;
        EXPECT_FALSE(world->CreateVehicle(vs).IsValid());
    }
    EXPECT_EQ(world->GetVehicleCount(), 0u);
}

} // namespace

int main(int argc, char** argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
