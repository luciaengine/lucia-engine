#include "Physics/PhysicsWorld.h"
#include "PhysicsECS/PhysicsWorldSettingsHelpers.h"
#include "PhysicsECS/Systems/PhysicsWorldBootstrapSystem.h"
#include "PhysicsECS/PhysicsWorldService.h"
#include "PhysicsECS/ContactSurfaceTable.h"
#include "Scene/SceneIOContext.h"
#include "Scene/SceneSchemaRegistry.h"
#include "ECS/ECSTemplates.h"
#include <gtest/gtest.h>

namespace GameEngine::Physics
{
class BoxPhysicsBackendTests : public testing::TestWithParam<PhysicsBackend> {};

TEST_P(BoxPhysicsBackendTests, UnitBoxAutomaticMassAndCenterOffsetUseAuthoredUnits)
{
    PhysicsWorldSettings settings;
    settings.backend = GetParam();
    settings.gravity = {};
    PhysicsWorld world(settings, nullptr);
    BodySettings box;
    box.shape = world.CreateShape(BoxShapeDef{{0.5f, 0.5f, 0.5f}});
    box.mass = 0;
    box.centerOfMassOffset = {0.1f, 0, 0};
    const auto body = world.CreateBody(box);
    ASSERT_TRUE(world.IsBodyValid(body));
    EXPECT_NEAR(world.GetCenterOfMassPosition(body).X, 0.1, 0.001);
    world.AddImpulse(body, {1000, 0, 0});
    EXPECT_NEAR(world.GetLinearVelocity(body).x, 1, 0.01);
}

TEST_P(BoxPhysicsBackendTests, AuthoredMinimumRestitutionStopsTheBallOnAnElasticFloor)
{
    PhysicsWorldSettings settings;
    settings.backend = GetParam();
    PhysicsWorld world(settings, nullptr);
    PhysicsECS::ContactSurfaceTable::Install(world);
    PhysicsMaterial material;
    material.restitution = 0;
    material.restitutionCombine = MaterialCombine::Minimum;
    BodySettings floor;
    floor.motionType = MotionType::Static;
    floor.restitution = 1;
    floor.layer = Layers::Static;
    floor.shape = world.CreateShape(PlaneShapeDef{});
    ASSERT_TRUE(world.IsBodyValid(world.CreateBody(floor)));
    BodySettings sphere;
    sphere.shape = world.CreateShape(SphereShapeDef{0.5f});
    sphere.materialIndex = PhysicsECS::ContactSurfaceTable::AddMaterial(material);
    sphere.position = {0, 3, 0};
    sphere.restitution = 0;
    const auto body = world.CreateBody(sphere);
    ASSERT_TRUE(world.IsBodyValid(body));
    bool landed = false;
    double peakAfterLanding = 0;
    for (int step = 0; step < 180; ++step)
    {
        world.Step(1.f / 60, 1);
        const auto height = world.GetBodyTransform(body).position.Y;
        landed |= height < 0.55;
        if (landed)
            peakAfterLanding = std::max(peakAfterLanding, height);
    }
    EXPECT_TRUE(landed);
    EXPECT_LT(peakAfterLanding, 0.58);
}

TEST_P(BoxPhysicsBackendTests, GravityScaleMassAndImpulseUseWorldUnits)
{
    PhysicsWorldSettings settings;
    settings.backend = GetParam();
    settings.gravity = {0, -4, 0};
    PhysicsWorld world(settings, nullptr);
    BodySettings sphere;
    sphere.mass = 2;
    sphere.gravityScale = 0.5f;
    sphere.linearDamping = 0;
    sphere.shape = world.CreateShape(SphereShapeDef{0.5f});
    const auto body = world.CreateBody(sphere);
    ASSERT_TRUE(world.IsBodyValid(body));
    world.AddImpulse(body, {6, 0, 0});
    for (int step = 0; step < 60; ++step)
        world.Step(1.f / 60, 1);
    const auto velocity = world.GetLinearVelocity(body);
    EXPECT_NEAR(velocity.x, 3, 0.01);
    EXPECT_NEAR(velocity.y, -2, 0.01);
    EXPECT_NEAR(world.GetBodyTransform(body).position.X, 3, 0.02);
}

TEST_P(BoxPhysicsBackendTests, DefaultStepKeepsAFallingSphereWithinFiveMillimetersOfThePlane)
{
    PhysicsWorldSettings settings;
    settings.backend = GetParam();
    PhysicsWorld world(settings, nullptr);
    BodySettings floor;
    floor.motionType = MotionType::Static;
    floor.layer = Layers::Static;
    floor.shape = world.CreateShape(PlaneShapeDef{});
    ASSERT_TRUE(world.IsBodyValid(world.CreateBody(floor)));
    BodySettings sphere;
    sphere.position = {0, 3, 0};
    sphere.shape = world.CreateShape(SphereShapeDef{0.5f});
    const auto body = world.CreateBody(sphere);
    ASSERT_TRUE(world.IsBodyValid(body));
    for (int step = 0; step < 180; ++step)
    {
        world.Step(1.f / 60);
        ASSERT_GT(world.GetBodyTransform(body).position.Y, 0.495) << "step " << step;
    }
    EXPECT_NEAR(world.GetBodyTransform(body).position.Y, 0.5, 0.002);
}

TEST_P(BoxPhysicsBackendTests, SphereStartsAndStaysOnDefaultGroundPlane)
{
    PhysicsWorldSettings settings;
    settings.backend = GetParam();
    PhysicsWorld world(settings, nullptr);
    BodySettings floor;
    floor.motionType = MotionType::Static;
    floor.layer = Layers::Static;
    floor.shape = world.CreateShape(PlaneShapeDef{}, {6000, 1, 6000});
    ASSERT_TRUE(world.IsBodyValid(world.CreateBody(floor)));
    BodySettings sphere;
    sphere.shape = world.CreateShape(SphereShapeDef{0.5f});
    sphere.position = {-1.25, 0.5, 0};
    sphere.layer = Layers::Dynamic;
    const auto body = world.CreateBody(sphere);
    ASSERT_TRUE(world.IsBodyValid(body));
    for (int step = 0; step < 180; ++step)
    {
        world.Step(1.f / 60, 1);
        ASSERT_NEAR(world.GetBodyTransform(body).position.Y, 0.5, 0.003) << "step " << step;
    }
}

TEST_P(BoxPhysicsBackendTests, DynamicSphereLandsOnStaticBoxAndCanBeQueried)
{
    PhysicsWorldSettings settings;
    settings.backend = GetParam();
    PhysicsWorld world(settings, nullptr);
    const auto floor = world.CreateShape(BoxShapeDef{{8, 0.5f, 8}});
    BodySettings body;
    body.shape = floor;
    body.motionType = MotionType::Static;
    body.layer = Layers::Static;
    body.position = {0, -0.5, 0};
    ASSERT_TRUE(world.IsBodyValid(world.CreateBody(body)));

    body.motionType = MotionType::Dynamic;
    body.shape = world.CreateShape(SphereShapeDef{0.5f});
    body.layer = Layers::Dynamic;
    body.position = {0, 3, 0};
    body.userData = 17;
    const auto moving = world.CreateBody(body);
    ASSERT_TRUE(world.IsBodyValid(moving));
    int began = 0;
    int persisted = 0;
    world.AddContactListener([&](const ContactEvent& event) {
        if (event.state == ContactState::Begin) ++began;
        if (event.state == ContactState::Persist) ++persisted;
    });
    for (int i = 0; i < 180; ++i)
        world.Step(1.f / 60, 4);
    EXPECT_GT(began, 0);
    EXPECT_GT(persisted, 0);
    EXPECT_NEAR(world.GetBodyTransform(moving).position.Y, 0.5, 0.04);
    RayCastQuery ray;
    ray.origin = {0, 5, 0};
    ray.direction = {0, -1, 0};
    ray.filter.layerMask = 1u << Layers::Dynamic;
    RayCastResult hit;
    ASSERT_TRUE(world.RayCast(ray, hit));
    EXPECT_EQ(hit.body, moving);
    EXPECT_EQ(hit.userData, 17u);
    EXPECT_NEAR(hit.distance, 4, 0.05);
    BoxOverlapQuery overlap;
    overlap.center = {0, 0.5, 0};
    overlap.filter = ray.filter;
    std::vector<OverlapResult> overlaps;
    ASSERT_TRUE(world.BoxOverlap(overlap, overlaps));
    ASSERT_EQ(overlaps.size(), 1u);
    EXPECT_EQ(overlaps.front().body, moving);
    world.DestroyBody(moving);
    EXPECT_FALSE(world.IsBodyValid(moving));
    EXPECT_FALSE(world.RayCast(ray, hit));
}

TEST_P(BoxPhysicsBackendTests, SensorReportsEntryAndExitWithoutBlockingTheBody)
{
    PhysicsWorldSettings settings;
    settings.backend = GetParam();
    settings.gravity = {};
    PhysicsWorld world(settings, nullptr);
    BodySettings sensor;
    sensor.shape = world.CreateShape(BoxShapeDef{{1, 1, 1}});
    sensor.motionType = MotionType::Static;
    sensor.isSensor = true;
    const auto trigger = world.CreateBody(sensor);
    BodySettings moving;
    moving.position = {-3, 0, 0};
    moving.shape = world.CreateShape(SphereShapeDef{0.25f});
    moving.linearVelocity = {4, 0, 0};
    moving.linearDamping = 0;
    const auto body = world.CreateBody(moving);
    ASSERT_TRUE(world.IsBodyValid(trigger));
    ASSERT_TRUE(world.IsBodyValid(body));
    std::vector<bool> transitions;
    world.AddTriggerListener([&transitions, trigger, body](const TriggerEvent& event) {
        if (event.trigger == trigger && event.other == body)
            transitions.push_back(event.isEntering);
    });
    for (int step = 0; step < 120; ++step)
        world.Step(1.f / 60, 2);
    EXPECT_EQ(transitions, (std::vector<bool>{true, false}));
    EXPECT_GT(world.GetBodyTransform(body).position.X, 3);
}

TEST_P(BoxPhysicsBackendTests, FastBodyStopsAtAWallWithoutAContactModifier)
{
    PhysicsWorldSettings settings;
    settings.backend = GetParam();
    settings.gravity = {};
    PhysicsWorld world(settings, nullptr);
    BodySettings wall;
    wall.motionType = MotionType::Static;
    wall.layer = Layers::Static;
    wall.shape = world.CreateShape(BoxShapeDef{{0.1f, 3.f, 3.f}});
    ASSERT_TRUE(world.IsBodyValid(world.CreateBody(wall)));
    BodySettings moving;
    moving.position = {-1, 0, 0};
    moving.shape = world.CreateShape(SphereShapeDef{0.12f});
    moving.linearVelocity = {120, 0, 0};
    moving.continuousCollision = true;
    const auto body = world.CreateBody(moving);
    ASSERT_TRUE(world.IsBodyValid(body));
    for (int step = 0; step < 3; ++step)
        world.Step(1.f / 60, 1);
    EXPECT_LT(world.GetBodyTransform(body).position.X, 0);
}

TEST_P(BoxPhysicsBackendTests, OutOfPlaneImpulseFollowsSelectedDimension)
{
    PhysicsWorldSettings settings;
    settings.backend = GetParam();
    settings.gravity = {};
    PhysicsWorld world(settings, nullptr);
    BodySettings body;
    body.position = {0, 0, 7};
    body.shape = world.CreateShape(BoxShapeDef{});
    const auto handle = world.CreateBody(body);
    ASSERT_TRUE(world.IsBodyValid(handle));
    world.AddImpulse(handle, {1, 0, 4});
    world.Step(1.f / 60, 1);
    EXPECT_GT(world.GetBodyTransform(handle).position.X, 0);
    if (GetParam() == PhysicsBackend::Box2D)
        EXPECT_DOUBLE_EQ(world.GetBodyTransform(handle).position.Z, 7);
    else
        EXPECT_GT(world.GetBodyTransform(handle).position.Z, 7);
}

TEST(BoxPhysicsScene, ChangingSolverKeepsProjectGravityAndSceneStepOverride)
{
    Scene::RegisterBuiltInSceneSchemas();
    auto* schema = Scene::SceneSchemaRegistry::Find("PhysicsWorldSettingsComponent");
    ASSERT_NE(schema, nullptr);
    ECS::World scene;
    const auto entity = scene.CreateEntity();
    std::string error;
    ASSERT_TRUE(schema->ApplyProperty(scene, entity, {}, "fixedtimestep", "0.025", &error));
    ASSERT_TRUE(schema->ApplyProperty(scene, entity, {}, "backend", "Box2D", &error));
    PhysicsWorldSettings project;
    project.gravity = {0, -3, 0};
    project.collisionSteps = 3;
    PhysicsECS::PhysicsWorldBootstrapSystem::SetProjectSettings(project);
    PhysicsECS::PhysicsWorldBootstrapSystem bootstrap;
    PhysicsECS::PhysicsWorldService::Shutdown();
    bootstrap.Update(scene, 0);
    const auto settings = PhysicsECS::PhysicsWorldService::GetSettings();
    PhysicsECS::PhysicsWorldService::Shutdown();
    PhysicsECS::PhysicsWorldBootstrapSystem::SetProjectSettings({});
    EXPECT_FLOAT_EQ(settings.gravity.y, -3);
    EXPECT_FLOAT_EQ(settings.fixedTimeStep, 0.025f);
    EXPECT_EQ(settings.collisionSteps, 3);
    EXPECT_EQ(settings.backend, PhysicsBackend::Box2D);
    std::vector<std::string> lines;
    schema->Serialize(scene, entity, Scene::SceneWriteContext::WithoutWorld(), lines);
    EXPECT_EQ(lines.size(), 2u);
}

TEST(BoxPhysicsScene, AuthoredBackendSurvivesProjectDefaultsAndBootstraps)
{
    Scene::RegisterBuiltInSceneSchemas();
    auto* schema = Scene::SceneSchemaRegistry::Find("PhysicsWorldSettingsComponent");
    ASSERT_NE(schema, nullptr);
    ECS::World scene;
    const auto entity = scene.CreateEntity();
    std::string error;
    ASSERT_TRUE(schema->ApplyProperty(scene, entity, {}, "backend", "Box2D", &error)) << error;
    EXPECT_FALSE(schema->ApplyProperty(scene, entity, {}, "backend", "unknown", &error));
    PhysicsECS::UpsertPhysicsWorldSettingsComponent(scene, {});
    std::vector<std::string> lines;
    schema->Serialize(scene, entity, Scene::SceneWriteContext::WithoutWorld(), lines);
    EXPECT_NE(std::find(lines.begin(), lines.end(), "PhysicsWorldSettingsComponent.backend = Box2D"), lines.end());
    PhysicsECS::PhysicsWorldBootstrapSystem bootstrap;
    PhysicsECS::PhysicsWorldService::Initialize({});
    scene.GetSimulationClock().Restore(42);
    PhysicsECS::PhysicsWorldBootstrapSystem::OnSceneReplaced(scene);
    bootstrap.Update(scene, 0);
    EXPECT_EQ(scene.GetSimulationClock().GetTick(), 42u);
    EXPECT_EQ(PhysicsECS::PhysicsWorldService::GetSettings().backend, PhysicsBackend::Box2D);
    PhysicsECS::PhysicsWorldService::Shutdown();
}

TEST(BoxPhysicsScene, UnspecifiedScenePrefersJoltAndHonorsProjectAndSceneChoices)
{
    SetProjectPhysicsBackend(PhysicsBackend::ProjectDefault);
    const auto expected = IsPhysicsBackendAvailable(PhysicsBackend::Jolt) ? PhysicsBackend::Jolt
                        : IsPhysicsBackendAvailable(PhysicsBackend::Box3D) ? PhysicsBackend::Box3D
                        : PhysicsBackend::Box2D;
    EXPECT_EQ(DefaultPhysicsBackend(), expected);
    EXPECT_EQ(ResolvePhysicsBackend(PhysicsWorldSettings{}.backend), expected);
    SetProjectPhysicsBackend(PhysicsBackend::Box3D);
    EXPECT_EQ(ResolvePhysicsBackend(PhysicsWorldSettings{}.backend), PhysicsBackend::Box3D);
    SetProjectPhysicsBackend(PhysicsBackend::Jolt);
    EXPECT_EQ(ResolvePhysicsBackend(PhysicsWorldSettings{}.backend), PhysicsBackend::Jolt);
    EXPECT_EQ(ResolvePhysicsBackend(PhysicsBackend::Box2D), PhysicsBackend::Box2D);
    SetProjectPhysicsBackend(PhysicsBackend::ProjectDefault);
}

TEST_P(BoxPhysicsBackendTests, SphereOverlapAndShapeCastsWorkAcrossBackends)
{
    PhysicsWorldSettings settings;
    settings.backend = GetParam();
    settings.gravity = {};
    PhysicsWorld world(settings, nullptr);

    const ShapeHandle boxShape = world.CreateShape(BoxShapeDef{{1.0f, 1.0f, 1.0f}});
    ASSERT_TRUE(boxShape.IsValid());

    BodySettings solid;
    solid.shape = boxShape;
    solid.motionType = MotionType::Static;
    solid.position = {5.0, 0.0, 0.0};
    solid.userData = 101;
    const BodyHandle solidBody = world.CreateBody(solid);
    ASSERT_TRUE(solidBody.IsValid());

    BodySettings sensor = solid;
    sensor.position = {2.5, 0.0, 0.0};
    sensor.isSensor = true;
    sensor.userData = 202;
    const BodyHandle sensorBody = world.CreateBody(sensor);
    ASSERT_TRUE(sensorBody.IsValid());

    world.OptimizeBroadphase();

    // SphereOverlap hits sensor when included, skips when ignoreSensors=true.
    std::vector<OverlapResult> overlaps;
    SphereOverlapQuery overlap;
    overlap.center = {2.5, 0.0, 0.0};
    overlap.radius = 0.5f;
    ASSERT_TRUE(world.SphereOverlap(overlap, overlaps, 16));
    EXPECT_EQ(overlaps.size(), 1u);
    EXPECT_EQ(overlaps[0].userData, 202u);

    overlap.filter.ignoreSensors = true;
    EXPECT_FALSE(world.SphereOverlap(overlap, overlaps, 16));

    // Invalid radius returns false cleanly.
    overlap.radius = 0.0f;
    overlap.filter.ignoreSensors = false;
    EXPECT_FALSE(world.SphereOverlap(overlap, overlaps, 16));

    // SphereCast along +X skips sensor when ignoreSensors=true and hits solid wall.
    SphereCastQuery sphereCast;
    sphereCast.origin = {0.0, 0.0, 0.0};
    sphereCast.radius = 0.4f;
    sphereCast.direction = {1.0f, 0.0f, 0.0f};
    sphereCast.maxDistance = 10.0f;
    sphereCast.filter.ignoreSensors = true;
    RayCastResult hit;
    ASSERT_TRUE(world.SphereCast(sphereCast, hit));
    EXPECT_EQ(hit.userData, 101u);
    EXPECT_NEAR(hit.distance, 3.6f, 0.1f);

    // CapsuleCast along +X hits solid wall.
    CapsuleCastQuery capsuleCast;
    capsuleCast.origin = {0.0, 0.0, 0.0};
    capsuleCast.radius = 0.3f;
    capsuleCast.halfHeight = 0.5f;
    capsuleCast.rotation = Quaternion::Identity();
    capsuleCast.direction = {1.0f, 0.0f, 0.0f};
    capsuleCast.maxDistance = 10.0f;
    capsuleCast.filter.ignoreSensors = true;
    hit = {};
    ASSERT_TRUE(world.CapsuleCast(capsuleCast, hit));
    EXPECT_EQ(hit.userData, 101u);
    EXPECT_NEAR(hit.distance, 3.7f, 0.1f);

    // Invalid negative radius fails cleanly.
    sphereCast.radius = -1.0f;
    EXPECT_FALSE(world.SphereCast(sphereCast, hit));
    capsuleCast.halfHeight = -1.0f;
    EXPECT_FALSE(world.CapsuleCast(capsuleCast, hit));
}

constexpr PhysicsBackend kBackends[] = {
#if GE_PHYSICS_HAS_BOX2D
    PhysicsBackend::Box2D,
#endif
#if GE_PHYSICS_HAS_BOX3D
    PhysicsBackend::Box3D,
#endif
#if GE_PHYSICS_BACKEND_JOLT
    PhysicsBackend::Jolt,
#endif
};
INSTANTIATE_TEST_SUITE_P(Physics, BoxPhysicsBackendTests, testing::ValuesIn(kBackends));
}
