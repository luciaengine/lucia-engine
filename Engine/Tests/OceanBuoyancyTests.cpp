#include "Ocean/OceanRenderFeature.h"
#include "Ocean/OceanTypes.h"
#include "Ocean/Systems/OceanBuoyancySystem.h"

#include "Components/Rendering/Ocean.h"
#include "Components/Transform.h"
#include "ECS/ECS.h"
#include "ECS/ECSTemplates.h"
#include "Engine/Rendering/RenderServices.h"
#include "Mathematics/Angle.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "Physics/PhysicsShapes.h"
#include "Physics/PhysicsWorld.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/PhysicsWorldService.h"
#include "PhysicsECS/Systems/PhysicsStepSystem.h"
#include "PhysicsECS/Systems/PhysicsWritebackSystem.h"
#include "Types/FormatNumber.h"

#include <gtest/gtest.h>

#include <cmath>

namespace GameEngine::Ocean
{
namespace
{

// 300 km out, between two 32-bit values: there a float steps by 31.25 mm and this one rounds by 15.5 mm.
constexpr float64 kFarFromTheOrigin = 300000.0155;
constexpr float64 kNearTheOrigin = 0.0155;
constexpr float32 kBoxHalfSize = 0.5f;
constexpr int32 kSteps = 600;
// The row's bound: a level box under a flat sea stays level.
constexpr float64 kMaxTiltDegrees = 0.01;

struct ScopedPhysicsWorld
{
    ScopedPhysicsWorld()
    {
        Physics::PhysicsWorldSettings settings{};
        settings.numThreads = 1;
        settings.maxBodies = 64;
        settings.maxBodyPairs = 64;
        settings.maxContactConstraints = 64;
        if (PhysicsECS::PhysicsWorldService::IsInitialized())
            PhysicsECS::PhysicsWorldService::Shutdown();
        PhysicsECS::PhysicsWorldService::Initialize(settings, nullptr);
    }
    ~ScopedPhysicsWorld() { PhysicsECS::PhysicsWorldService::Shutdown(); }
};

struct FloatResult
{
    float64 TiltDegrees = 0.0;
    float64 HeightAboveSea = 0.0;
};

// The angle between a body's up axis and world up. It comes from the horizontal part of the up axis:
// a 32-bit up.y rounds to 1 under 0.014 degrees.
float64 TiltDegrees(const Mathematics::Quaternion& rotation)
{
    const Mathematics::Vector3 up = rotation.Rotate(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const float64 upHorizontal = std::hypot(static_cast<float64>(up.x), static_cast<float64>(up.z));
    return Mathematics::ToDegrees(static_cast<float32>(std::atan2(upHorizontal, static_cast<float64>(up.y))));
}

// A box floats on a flat sea at sea level 0, at (horizontal, 0, horizontal), for kSteps physics steps in
// the order of a frame: the step, the writeback, then the buoyancy forces for the next step. The body
// starts at startRotation; scale is the entity's Transform scale, which the physics box does not take.
FloatResult FloatABoxAt(float64 horizontal, const Mathematics::Quaternion& startRotation,
                        const Mathematics::Vector3& scale)
{
    ScopedPhysicsWorld physicsScope;
    Physics::PhysicsWorld& physics = PhysicsECS::PhysicsWorldService::Get();

    Engine::Renderer::RenderServices renderServices;
    OceanRenderFeature& ocean = renderServices.EnsureFeature<OceanRenderFeature>();
    ocean.SetHasOcean(true);
    OceanParamsGPU params{};
    params.SeaLevel = 0.0f;
    params.GerstnerWaveCount = 0u;
    ocean.SetParams(params);

    const Mathematics::WorldPosition start{horizontal, 0.0, horizontal};
    Physics::BoxShapeDef box{};
    box.halfExtents = Mathematics::Vector3(kBoxHalfSize, kBoxHalfSize, kBoxHalfSize);
    Physics::BodySettings settings{};
    settings.shape = physics.CreateShape(box);
    settings.motionType = Physics::MotionType::Dynamic;
    settings.mass = 1.0f;
    settings.position = start;
    settings.rotation = startRotation;
    Components::PhysicsBody body{};
    body.body = physics.CreateBody(settings);
    body.initialized = true;

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    world.AddComponentImmediate<Components::Transform>(
        entity, Components::Transform::FromTRS(start, startRotation, scale));
    Components::WorldTransform worldTransform{};
    worldTransform.Position = start;
    worldTransform.Basis = world.GetComponent<Components::Transform>(entity)->Basis;
    world.AddComponentImmediate<Components::WorldTransform>(entity, worldTransform);
    world.AddComponentImmediate<Components::PhysicsBody>(entity, body);
    world.AddComponentImmediate<Components::OceanBuoyancy>(entity, Components::OceanBuoyancy{});

    OceanBuoyancySystem buoyancy(&renderServices);
    PhysicsECS::PhysicsStepSystem step;
    PhysicsECS::PhysicsWritebackSystem writeback;
    const float32 stepSeconds = PhysicsECS::PhysicsWorldService::GetSettings().fixedTimeStep;
    for (int32 i = 0; i < kSteps; ++i)
    {
        buoyancy.Update(world, stepSeconds);
        step.Update(world, stepSeconds);
        writeback.Update(world, stepSeconds);
    }

    const Physics::Transform pose = physics.GetBodyTransform(body.body);
    FloatResult result{};
    result.TiltDegrees = TiltDegrees(pose.rotation);
    result.HeightAboveSea = pose.position.Y;
    return result;
}

FloatResult FloatALevelBoxAt(float64 horizontal)
{
    return FloatABoxAt(horizontal, Mathematics::Quaternion::Identity(), Mathematics::Vector3(1.0f, 1.0f, 1.0f));
}

// Buoyancy acts at points offset from the body's exact position. 300 km out a box stays level under a flat
// sea and floats at the same height as at the origin: no force acts at a point rounded off its body.
TEST(OceanBuoyancyTests, ABoxFloatingFarFromTheOriginStaysLevelUnderAFlatSeaAsAtTheOrigin)
{
    const FloatResult nearTheOrigin = FloatALevelBoxAt(kNearTheOrigin);
    const FloatResult farFromTheOrigin = FloatALevelBoxAt(kFarFromTheOrigin);

    EXPECT_LT(nearTheOrigin.TiltDegrees, kMaxTiltDegrees) << "the box tilts under a flat sea at the origin";
    EXPECT_LT(farFromTheOrigin.TiltDegrees, kMaxTiltDegrees) << "the box tilts under a flat sea 300 km out";
    constexpr float64 kHeightToleranceMeters = 0.001;
    EXPECT_NEAR(farFromTheOrigin.HeightAboveSea, nearTheOrigin.HeightAboveSea, kHeightToleranceMeters)
        << "the box floats at another height 300 km out";
}

// The probe footprint is in meters at any Transform scale, along the body's local X and Z. A box with a
// Transform scale of 0.01 and a 30-degree yaw, started 10 degrees off level, rights itself at the origin
// and 300 km out.
TEST(OceanBuoyancyTests, AScaledTurnedBoxStartedOffLevelRightsItselfAtTheOriginAnd300KilometersOut)
{
    constexpr float32 kYawDegrees = 30.0f;
    constexpr float32 kStartTiltDegrees = 10.0f;
    constexpr float32 kTransformScale = 0.01f;
    const Mathematics::Quaternion yaw =
        Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 1.0f, 0.0f), Mathematics::ToRadians(kYawDegrees));
    const Mathematics::Quaternion tilt = Mathematics::Quaternion::FromAxisAngle(
        Mathematics::Vector3(1.0f, 0.0f, 0.0f), Mathematics::ToRadians(kStartTiltDegrees));
    const Mathematics::Quaternion start = yaw * tilt;
    const Mathematics::Vector3 scale(kTransformScale, kTransformScale, kTransformScale);
    ASSERT_NEAR(TiltDegrees(start), kStartTiltDegrees, 1e-3);

    const FloatResult nearTheOrigin = FloatABoxAt(kNearTheOrigin, start, scale);
    const FloatResult farFromTheOrigin = FloatABoxAt(kFarFromTheOrigin, start, scale);

    RecordProperty("TiltDegreesNearTheOrigin", FormatDouble(nearTheOrigin.TiltDegrees));
    RecordProperty("TiltDegreesFarFromTheOrigin", FormatDouble(farFromTheOrigin.TiltDegrees));
    EXPECT_LT(nearTheOrigin.TiltDegrees, kMaxTiltDegrees) << "the box does not right itself at the origin";
    EXPECT_LT(farFromTheOrigin.TiltDegrees, kMaxTiltDegrees) << "the box does not right itself 300 km out";
}

TEST(OceanBuoyancyTests, CustomProbesApplyAsymmetricHullPitchTorque)
{
    auto runHull = [](const Components::OceanBuoyancy& config, float64 horizontal)
    {
        ScopedPhysicsWorld physicsScope;
        Physics::PhysicsWorld& physics = PhysicsECS::PhysicsWorldService::Get();

        Engine::Renderer::RenderServices renderServices;
        OceanRenderFeature& ocean = renderServices.EnsureFeature<OceanRenderFeature>();
        ocean.SetHasOcean(true);
        OceanParamsGPU params{};
        params.SeaLevel = 0.0f;
        params.GerstnerWaveCount = 0u;
        ocean.SetParams(params);

        const Mathematics::WorldPosition start{horizontal, 0.0, horizontal};
        Physics::BoxShapeDef box{};
        box.halfExtents = Mathematics::Vector3(0.5f, 0.5f, 2.0f);
        Physics::BodySettings settings{};
        settings.shape = physics.CreateShape(box);
        settings.motionType = Physics::MotionType::Dynamic;
        settings.mass = 1.0f;
        settings.position = start;
        settings.rotation = Mathematics::Quaternion::Identity();
        Components::PhysicsBody body{};
        body.body = physics.CreateBody(settings);
        body.initialized = true;

        ECS::World world;
        const ECS::EntityHandle entity = world.CreateEntity();
        world.AddComponentImmediate<Components::Transform>(
            entity, Components::Transform::FromTRS(start, settings.rotation, Mathematics::Vector3(1.0f, 1.0f, 1.0f)));
        Components::WorldTransform wt{};
        wt.Position = start;
        world.AddComponentImmediate<Components::WorldTransform>(entity, wt);
        world.AddComponentImmediate<Components::PhysicsBody>(entity, body);
        world.AddComponentImmediate<Components::OceanBuoyancy>(entity, config);

        OceanBuoyancySystem buoyancy(&renderServices);
        PhysicsECS::PhysicsStepSystem step;
        PhysicsECS::PhysicsWritebackSystem writeback;
        const float32 dt = PhysicsECS::PhysicsWorldService::GetSettings().fixedTimeStep;
        for (int32 i = 0; i < 60; ++i)
        {
            buoyancy.Update(world, dt);
            step.Update(world, dt);
            writeback.Update(world, dt);
        }
        return physics.GetBodyTransform(body.body).rotation.Rotate(Mathematics::Vector3(0.0f, 0.0f, 1.0f));
    };

    // Bow-heavy custom probe weights lift the bow (+Z) higher than the stern (-Z), producing pitch.
    Components::OceanBuoyancy custom{};
    custom.Mode = Components::OceanBuoyancyMode::CustomProbes;
    custom.ProbeCount = 2u;
    custom.ProbeOffsetX[0] = 0.0f;
    custom.ProbeOffsetY[0] = 0.0f;
    custom.ProbeOffsetZ[0] = 1.5f;
    custom.ProbeWeight[0] = 3.0f;
    custom.ProbeOffsetX[1] = 0.0f;
    custom.ProbeOffsetY[1] = 0.0f;
    custom.ProbeOffsetZ[1] = -1.5f;
    custom.ProbeWeight[1] = 1.0f;

    const Mathematics::Vector3 forwardNear = runHull(custom, kNearTheOrigin);
    const Mathematics::Vector3 forwardFar = runHull(custom, kFarFromTheOrigin);
    EXPECT_GT(forwardNear.y, 0.02f) << "heavier bow probe should pitch the bow (+Z) upward";
    EXPECT_NEAR(forwardFar.y, forwardNear.y, 1e-3f) << "custom probe pitch should match 300 km out";

    // ProbeCount == 0 in CustomProbes mode falls back to symmetric FourCornerProbes and stays level.
    Components::OceanBuoyancy fallback{};
    fallback.Mode = Components::OceanBuoyancyMode::CustomProbes;
    fallback.ProbeCount = 0u;
    const Mathematics::Vector3 fallbackForward = runHull(fallback, kNearTheOrigin);
    EXPECT_NEAR(fallbackForward.y, 0.0f, 1e-3f);
}

TEST(OceanBuoyancyTests, AlignNormalTiltsBodyTowardSlopedWaveNormal)
{
    auto runAlign = [](float32 alignStrength)
    {
        ScopedPhysicsWorld physicsScope;
        Physics::PhysicsWorld& physics = PhysicsECS::PhysicsWorldService::Get();

        Engine::Renderer::RenderServices renderServices;
        OceanRenderFeature& ocean = renderServices.EnsureFeature<OceanRenderFeature>();
        ocean.SetHasOcean(true);
        OceanParamsGPU params{};
        params.SeaLevel = 0.0f;
        params.GerstnerWaveCount = 1u;
        params.Waves[0].DirectionX = 1.0f;
        params.Waves[0].DirectionZ = 0.0f;
        params.Waves[0].Wavelength = 40.0f;
        params.Waves[0].Amplitude = 2.0f;
        params.Waves[0].Steepness = 0.0f;
        params.Waves[0].Speed = 0.0f;
        params.Time = 0.0f;
        ocean.SetParams(params);

        // At x = 0, sin(k * x) = 0 and cos(k * x) = 1 -> positive dHeight/dX -> normal tilts toward -X.
        const Mathematics::WorldPosition start{0.0, 0.0, 0.0};
        Physics::BoxShapeDef box{};
        box.halfExtents = Mathematics::Vector3(kBoxHalfSize, kBoxHalfSize, kBoxHalfSize);
        Physics::BodySettings settings{};
        settings.shape = physics.CreateShape(box);
        settings.motionType = Physics::MotionType::Dynamic;
        settings.mass = 1.0f;
        settings.position = start;
        settings.rotation = Mathematics::Quaternion::Identity();
        Components::PhysicsBody body{};
        body.body = physics.CreateBody(settings);
        body.initialized = true;

        Components::OceanBuoyancy alignConfig{};
        alignConfig.Mode = Components::OceanBuoyancyMode::AlignNormal;
        alignConfig.ProbeRadius = 0.05f;
        alignConfig.NormalAlignStrength = alignStrength;

        ECS::World world;
        const ECS::EntityHandle entity = world.CreateEntity();
        world.AddComponentImmediate<Components::Transform>(
            entity, Components::Transform::FromTRS(start, settings.rotation, Mathematics::Vector3(1.0f, 1.0f, 1.0f)));
        Components::WorldTransform wt{};
        wt.Position = start;
        world.AddComponentImmediate<Components::WorldTransform>(entity, wt);
        world.AddComponentImmediate<Components::PhysicsBody>(entity, body);
        world.AddComponentImmediate<Components::OceanBuoyancy>(entity, alignConfig);

        OceanBuoyancySystem buoyancy(&renderServices);
        PhysicsECS::PhysicsStepSystem step;
        PhysicsECS::PhysicsWritebackSystem writeback;
        const float32 dt = PhysicsECS::PhysicsWorldService::GetSettings().fixedTimeStep;
        for (int32 i = 0; i < 30; ++i)
        {
            buoyancy.Update(world, dt);
            step.Update(world, dt);
            writeback.Update(world, dt);
        }

        return physics.GetBodyTransform(body.body).rotation.Rotate(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    };

    const Mathematics::Vector3 upNoTorque = runAlign(0.0f);
    const Mathematics::Vector3 upAligned = runAlign(10.0f);
    EXPECT_NEAR(upNoTorque.x, 0.0f, 1e-3f) << "AlignNormal with zero strength should apply no corner torque";
    EXPECT_LT(upAligned.x, -0.05f) << "AlignNormal should tilt the body's up axis toward the sloped wave normal";
}

TEST(OceanBuoyancyTests, AnisotropicDragDampsLateralDriftFasterThanForwardMotion)
{
    auto runWithYaw = [](float32 yawDegrees)
    {
        ScopedPhysicsWorld physicsScope;
        Physics::PhysicsWorld& physics = PhysicsECS::PhysicsWorldService::Get();

        Engine::Renderer::RenderServices renderServices;
        OceanRenderFeature& ocean = renderServices.EnsureFeature<OceanRenderFeature>();
        ocean.SetHasOcean(true);
        OceanParamsGPU params{};
        params.SeaLevel = 0.0f;
        params.GerstnerWaveCount = 0u;
        ocean.SetParams(params);

        const Mathematics::Quaternion yaw = Mathematics::Quaternion::FromAxisAngle(
            Mathematics::Vector3(0.0f, 1.0f, 0.0f), Mathematics::ToRadians(yawDegrees));
        const Mathematics::Vector3 localRight = yaw.Rotate(Mathematics::Vector3(1.0f, 0.0f, 0.0f));
        const Mathematics::Vector3 localForward = yaw.Rotate(Mathematics::Vector3(0.0f, 0.0f, 1.0f));

        const Mathematics::WorldPosition start{0.0, -0.25, 0.0};
        Physics::BoxShapeDef box{};
        box.halfExtents = Mathematics::Vector3(kBoxHalfSize, kBoxHalfSize, kBoxHalfSize);
        Physics::BodySettings settings{};
        settings.shape = physics.CreateShape(box);
        settings.motionType = Physics::MotionType::Dynamic;
        settings.mass = 1.0f;
        settings.position = start;
        settings.rotation = yaw;
        settings.gravityScale = 0.0f;
        settings.linearDamping = 0.0f;
        Components::PhysicsBody body{};
        body.body = physics.CreateBody(settings);
        body.initialized = true;
        physics.SetLinearVelocity(body.body, (localRight + localForward) * 4.0f);

        Components::OceanBuoyancy config{};
        config.BuoyancyStrength = 0.0f;
        config.UseAnisotropicDrag = true;
        config.DragInWaterRight = 4.0f;
        config.DragInWaterUp = 1.0f;
        config.DragInWaterForward = 0.25f;

        ECS::World world;
        const ECS::EntityHandle entity = world.CreateEntity();
        world.AddComponentImmediate<Components::Transform>(
            entity, Components::Transform::FromTRS(start, yaw, Mathematics::Vector3(1.0f, 1.0f, 1.0f)));
        Components::WorldTransform wt{};
        wt.Position = start;
        world.AddComponentImmediate<Components::WorldTransform>(entity, wt);
        world.AddComponentImmediate<Components::PhysicsBody>(entity, body);
        world.AddComponentImmediate<Components::OceanBuoyancy>(entity, config);

        OceanBuoyancySystem buoyancy(&renderServices);
        PhysicsECS::PhysicsStepSystem step;
        const float32 dt = PhysicsECS::PhysicsWorldService::GetSettings().fixedTimeStep;
        for (int32 i = 0; i < 20; ++i)
        {
            buoyancy.Update(world, dt);
            step.Update(world, dt);
        }

        const Physics::Vector3 v = physics.GetLinearVelocity(body.body);
        const float32 vRight = Mathematics::Vector3::Dot(Mathematics::Vector3(v.x, v.y, v.z), localRight);
        const float32 vForward = Mathematics::Vector3::Dot(Mathematics::Vector3(v.x, v.y, v.z), localForward);
        return std::pair<float32, float32>{vRight, vForward};
    };

    const auto [right0, fwd0] = runWithYaw(0.0f);
    EXPECT_LT(right0, fwd0 * 0.5f) << "lateral velocity should damp significantly faster than forward velocity";

    const auto [right90, fwd90] = runWithYaw(90.0f);
    EXPECT_NEAR(right90, right0, 1e-3f) << "anisotropic drag should follow rotated local Right axis";
    EXPECT_NEAR(fwd90, fwd0, 1e-3f) << "anisotropic drag should follow rotated local Forward axis";
}

} // namespace
} // namespace GameEngine::Ocean
