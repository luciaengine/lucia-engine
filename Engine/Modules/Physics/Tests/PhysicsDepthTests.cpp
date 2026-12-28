#include "Physics/BatchedPhysicsQuery.h"
#include "Physics/GeometryCollection.h"
#include "Physics/OceanBuoyancy.h"
#include "Physics/PhysicsBackend.h"
#include "Physics/PhysicsConstraints.h"
#include "Physics/PhysicsShapes.h"
#include "Physics/PhysicsWorld.h"

#include "PhysicsECS/Components/BuoyancyComponent.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/PhysicsWorldService.h"
#include "PhysicsECS/Systems/OceanBuoyancySystem.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Networking/PhysicsRollback.h"
#include "NetworkingECS/NetworkPhysicsRollbackBridge.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Physics;

namespace
{
constexpr float32 kFixedDt = 1.0f / 60.0f;

PhysicsWorldSettings MakeJoltSettings(bool deterministic = true)
{
    PhysicsWorldSettings settings{};
    settings.backend = PhysicsBackend::Jolt;
    settings.numThreads = 1;
    settings.collisionSteps = 4;
    settings.fixedTimeStep = kFixedDt;
    settings.deterministicMode = deterministic;
    return settings;
}

struct ScopedPhysicsWorldService
{
    explicit ScopedPhysicsWorldService(const PhysicsWorldSettings& settings)
    {
        PhysicsECS::PhysicsWorldService::Initialize(settings, nullptr);
    }
    ~ScopedPhysicsWorldService()
    {
        PhysicsECS::PhysicsWorldService::Shutdown();
    }
};

bool RayResultsEqual(const RayCastResult& a, const RayCastResult& b)
{
    if (a.body.Value() != b.body.Value() || a.userData != b.userData)
        return false;
    if (std::abs(a.distance - b.distance) > 1.0e-5f)
        return false;
    if (std::abs(a.hitPoint.X - b.hitPoint.X) > 1.0e-5 ||
        std::abs(a.hitPoint.Y - b.hitPoint.Y) > 1.0e-5 ||
        std::abs(a.hitPoint.Z - b.hitPoint.Z) > 1.0e-5)
    {
        return false;
    }
    if (std::abs(a.hitNormal.x - b.hitNormal.x) > 1.0e-4f ||
        std::abs(a.hitNormal.y - b.hitNormal.y) > 1.0e-4f ||
        std::abs(a.hitNormal.z - b.hitNormal.z) > 1.0e-4f)
    {
        return false;
    }
    return true;
}

} // namespace

TEST(PhysicsDepthTests, FullOpaqueSolverStateSaveRestorePreservesDeterminismAndSleep)
{
    if (!IsPhysicsBackendAvailable(PhysicsBackend::Jolt))
        GTEST_SKIP() << "Jolt backend is not built in this configuration";

    PhysicsWorld world(MakeJoltSettings(true), nullptr);

    const ShapeHandle groundShape = world.CreateShape(BoxShapeDef{Vector3(20.0f, 0.5f, 20.0f)});
    const ShapeHandle boxShape = world.CreateShape(BoxShapeDef{Vector3(0.5f, 0.5f, 0.5f)});
    ASSERT_TRUE(groundShape.IsValid());
    ASSERT_TRUE(boxShape.IsValid());

    BodySettings ground{};
    ground.shape = groundShape;
    ground.motionType = MotionType::Static;
    ground.layer = Layers::Static;
    ground.position = WorldPosition{0.0, -0.5, 0.0};
    ground.userData = 1u;
    const BodyHandle groundBody = world.CreateBody(ground);
    ASSERT_TRUE(groundBody.IsValid());

    BodySettings boxA{};
    boxA.shape = boxShape;
    boxA.motionType = MotionType::Dynamic;
    boxA.layer = Layers::Dynamic;
    boxA.position = WorldPosition{0.0, 2.0, 0.0};
    boxA.userData = 10u;
    const BodyHandle bodyA = world.CreateBody(boxA);

    BodySettings boxB = boxA;
    boxB.position = WorldPosition{0.0, 3.1, 0.0};
    boxB.userData = 20u;
    const BodyHandle bodyB = world.CreateBody(boxB);

    BodySettings sleepingBox = boxA;
    sleepingBox.position = WorldPosition{5.0, 0.5, 0.0};
    sleepingBox.startAwake = false;
    sleepingBox.userData = 30u;
    const BodyHandle sleepBody = world.CreateBody(sleepingBox);

    ASSERT_TRUE(bodyA.IsValid());
    ASSERT_TRUE(bodyB.IsValid());
    ASSERT_TRUE(sleepBody.IsValid());

    DistanceConstraintSettings tether{};
    tether.bodyA = bodyA;
    tether.bodyB = bodyB;
    tether.anchorA = WorldPosition{0.0, 2.0, 0.0};
    tether.anchorB = WorldPosition{0.0, 3.1, 0.0};
    tether.minDistance = 0.9f;
    tether.maxDistance = 1.4f;
    const ConstraintHandle constraint = world.CreateConstraint(tether);
    ASSERT_TRUE(constraint.IsValid());

    // Step until contact manifolds and warm-start impulses establish.
    for (int i = 0; i < 15; ++i)
        world.Step(kFixedDt, 4);

    world.SetBodyActive(sleepBody, false);
    ASSERT_FALSE(world.IsBodyActive(sleepBody));

    std::vector<uint8> snapshot;
    ASSERT_TRUE(world.SaveSolverState(snapshot, SolverStateMask::All));
    ASSERT_FALSE(snapshot.empty());

    // Corrupted opaque state blob must be rejected cleanly by integrity check.
    std::vector<uint8> corrupted = snapshot;
    corrupted.back() ^= 0xFFu;
    EXPECT_FALSE(world.RestoreSolverState(corrupted));
    EXPECT_FALSE(world.RestoreSolverState(std::span<const uint8>(snapshot.data(), 8u)));

    PhysicsDeterminismCheckResult immediateCheck{};
    ASSERT_TRUE(world.ValidateSolverState(snapshot, immediateCheck));
    EXPECT_TRUE(immediateCheck.Valid);
    EXPECT_TRUE(immediateCheck.Matches);
    EXPECT_EQ(immediateCheck.RecordedBytes, static_cast<uint32>(snapshot.size()));

    // Reference forward rollout of 20 steps.
    for (int i = 0; i < 20; ++i)
        world.Step(kFixedDt, 4);

    std::vector<uint8> expectedPost;
    ASSERT_TRUE(world.SaveSolverState(expectedPost, SolverStateMask::All));
    const uint64 expectedChecksum = world.ComputeDeterministicBodyChecksum();

    // Perturb state heavily and wake the sleeping body.
    world.AddImpulse(bodyA, Vector3(25.0f, 15.0f, -10.0f));
    world.SetBodyActive(sleepBody, true);
    world.AddImpulse(sleepBody, Vector3(0.0f, 10.0f, 0.0f));
    for (int i = 0; i < 8; ++i)
        world.Step(kFixedDt, 4);
    EXPECT_NE(world.ComputeDeterministicBodyChecksum(), expectedChecksum);

    // Restore snapshot: sleeping island stays asleep and replay matches byte-for-byte.
    ASSERT_TRUE(world.RestoreSolverState(snapshot));
    EXPECT_FALSE(world.IsBodyActive(sleepBody));

    for (int i = 0; i < 20; ++i)
        world.Step(kFixedDt, 4);

    PhysicsDeterminismCheckResult replayCheck{};
    ASSERT_TRUE(world.ValidateSolverState(expectedPost, replayCheck));
    EXPECT_TRUE(replayCheck.Valid);
    EXPECT_TRUE(replayCheck.Matches) << "mismatchOffset=" << replayCheck.MismatchOffset;
    EXPECT_EQ(world.ComputeDeterministicBodyChecksum(), expectedChecksum);

    PhysicsDeterminismCheckResult helperCheck{};
    ASSERT_TRUE(world.VerifyDeterminismReplay(kFixedDt, 4, 12u, helperCheck));
    EXPECT_TRUE(helperCheck.Valid);
    EXPECT_TRUE(helperCheck.Matches);
}

TEST(PhysicsDepthTests, DeterminismDiagnosticsAndSortedBodyChecksumAreOrderIndependent)
{
    if (!IsPhysicsBackendAvailable(PhysicsBackend::Jolt))
        GTEST_SKIP() << "Jolt backend is not built in this configuration";

    PhysicsWorld worldA(MakeJoltSettings(true), nullptr);
    PhysicsWorld worldB(MakeJoltSettings(true), nullptr);

    const PhysicsDeterminismInfo info = worldA.GetDeterminismInfo();
    EXPECT_EQ(info.CrossPlatformDeterministic, worldA.IsCrossPlatformDeterministicEnabled());
    EXPECT_EQ(info.CrossPlatformDeterministic, IsCrossPlatformDeterministicEnabled());
    EXPECT_TRUE(info.SupportsOpaqueSolverState);
    EXPECT_TRUE(info.SortedStepVerification);

    const ShapeHandle shapeA = worldA.CreateShape(SphereShapeDef{0.5f});
    const ShapeHandle shapeB = worldB.CreateShape(SphereShapeDef{0.5f});

    BodySettings first{};
    first.motionType = MotionType::Dynamic;
    first.position = WorldPosition{1.0, 5.0, -2.0};
    first.linearVelocity = Vector3(1.5f, 0.0f, -0.5f);
    first.userData = 100u;

    BodySettings second{};
    second.motionType = MotionType::Dynamic;
    second.position = WorldPosition{-3.0, 7.0, 4.0};
    second.linearVelocity = Vector3(-0.75f, 0.25f, 1.0f);
    second.userData = 200u;

    first.shape = shapeA;
    second.shape = shapeA;
    ASSERT_TRUE(worldA.CreateBody(first).IsValid());
    ASSERT_TRUE(worldA.CreateBody(second).IsValid());

    // Create in reversed order inside worldB; sorted checksum must agree identically.
    first.shape = shapeB;
    second.shape = shapeB;
    ASSERT_TRUE(worldB.CreateBody(second).IsValid());
    ASSERT_TRUE(worldB.CreateBody(first).IsValid());

    std::vector<DeterministicBodyRecord> sortedA;
    std::vector<DeterministicBodyRecord> sortedB;
    const uint64 hashA = worldA.ComputeDeterministicBodyChecksum(&sortedA);
    const uint64 hashB = worldB.ComputeDeterministicBodyChecksum(&sortedB);

    ASSERT_EQ(sortedA.size(), 2u);
    ASSERT_EQ(sortedB.size(), 2u);
    EXPECT_EQ(sortedA[0].UserData, 100u);
    EXPECT_EQ(sortedA[1].UserData, 200u);
    EXPECT_EQ(hashA, hashB);
}

TEST(PhysicsDepthTests, RollbackBridgePreserves64BitWorldPositionAndOpaqueSolverState)
{
    if (!IsPhysicsBackendAvailable(PhysicsBackend::Jolt))
        GTEST_SKIP() << "Jolt backend is not built in this configuration";

    const PhysicsDeterminismInfo info = PhysicsWorld(MakeJoltSettings(true), nullptr).GetDeterminismInfo();
    if (!info.DoublePrecisionPositions)
        GTEST_SKIP() << "Jolt build does not enable double-precision world positions";

    PhysicsWorld authWorld(MakeJoltSettings(true), nullptr);
    PhysicsWorld clientWorld(MakeJoltSettings(true), nullptr);

    const ShapeHandle authShape = authWorld.CreateShape(BoxShapeDef{Vector3(0.5f, 0.5f, 0.5f)});
    const ShapeHandle clientShape = clientWorld.CreateShape(BoxShapeDef{Vector3(0.5f, 0.5f, 0.5f)});

    const WorldPosition farOrigin{10000000.125, 20.375, -5000000.625};
    BodySettings settings{};
    settings.motionType = MotionType::Dynamic;
    settings.linearDamping = 0.0f;
    settings.angularDamping = 0.0f;
    settings.allowSleep = true;
    settings.position = farOrigin;
    settings.linearVelocity = Vector3(2.0f, 0.0f, -1.0f);
    settings.shape = authShape;
    const BodyHandle authBody = authWorld.CreateBody(settings);
    settings.shape = clientShape;
    const BodyHandle clientBody = clientWorld.CreateBody(settings);
    ASSERT_TRUE(authBody.IsValid());
    ASSERT_TRUE(clientBody.IsValid());

    const std::array<NetworkingECS::RollbackBodyBinding, 1> authBindings{{{77ull, authBody}}};
    const std::array<NetworkingECS::RollbackBodyBinding, 1> clientBindings{{{77ull, clientBody}}};

    NetworkingECS::NetworkPhysicsRollbackBridge authBridge(64u);
    NetworkingECS::NetworkPhysicsRollbackBridge clientBridge(64u);

    Networking::PhysicsWorldSnapshot authSnap5{};
    WorldPosition authPosAtTick5{};
    for (uint32 tick = 1u; tick <= 8u; ++tick)
    {
        if (tick == 5u)
        {
            // Sub-float32-ULP offset at X=10,000,000 m: float32 truncation would erase this 0.25 m error!
            Transform drifted = clientWorld.GetBodyTransform(clientBody);
            drifted.position.X += 0.25;
            clientWorld.SetBodyTransform(clientBody, drifted, ActivationMode::Activate);
        }

        authWorld.Step(kFixedDt, 4);
        clientWorld.Step(kFixedDt, 4);

        const Networking::PhysicsWorldSnapshot snap = authBridge.CaptureSnapshot(authWorld, tick, authBindings);
        clientBridge.CaptureSnapshot(clientWorld, tick, clientBindings);
        if (tick == 5u)
        {
            authSnap5 = snap;
            authPosAtTick5 = authWorld.GetBodyTransform(authBody).position;
        }
    }

    // Round-trip through binary wire encoding and verify exact 64-bit WorldPosition + solver state survive.
    const std::vector<uint8> encoded = Networking::PhysicsSnapshotBuffer::Encode(authSnap5);
    Networking::PhysicsWorldSnapshot decoded{};
    ASSERT_TRUE(Networking::PhysicsSnapshotBuffer::Decode(encoded, decoded));

    WorldPosition exactPos{};
    ASSERT_TRUE(NetworkingECS::NetworkPhysicsRollbackBridge::TryExtractExactPosition(decoded, 77ull, exactPos));
    EXPECT_DOUBLE_EQ(exactPos.X, authPosAtTick5.X);
    EXPECT_DOUBLE_EQ(exactPos.Y, authPosAtTick5.Y);
    EXPECT_DOUBLE_EQ(exactPos.Z, authPosAtTick5.Z);
    EXPECT_NE(exactPos.X, static_cast<double>(decoded.Bodies[0].Position.x));
    EXPECT_GT(std::abs(exactPos.X - 10000000.125), 0.1);

    std::span<const uint8> solverBytes;
    EXPECT_TRUE(NetworkingECS::NetworkPhysicsRollbackBridge::TryExtractSolverState(decoded, solverBytes));
    EXPECT_FALSE(solverBytes.empty());

    const NetworkingECS::RollbackReconcileResult reconcile = clientBridge.ReconcileAndResimulate(
        clientWorld,
        decoded,
        8u,
        kFixedDt,
        0.05f,
        clientBindings);

    EXPECT_TRUE(reconcile.Corrected);
    EXPECT_TRUE(reconcile.RestoredOpaqueSolverState);
    EXPECT_EQ(reconcile.ResimulatedTicks, 3u);
    EXPECT_NEAR(reconcile.MaxPositionError, 0.25f, 1.0e-3f);

    const WorldPosition finalAuth = authWorld.GetBodyTransform(authBody).position;
    const WorldPosition finalClient = clientWorld.GetBodyTransform(clientBody).position;
    EXPECT_DOUBLE_EQ(finalAuth.X, finalClient.X);
    EXPECT_DOUBLE_EQ(finalAuth.Y, finalClient.Y);
    EXPECT_DOUBLE_EQ(finalAuth.Z, finalClient.Z);
}

TEST(PhysicsDepthTests, ArchimedesBuoyancyEquilibriumQuadraticDragAndStabilization)
{
    const Vector3 gravity(0.0f, -9.81f, 0.0f);
    constexpr float32 kWaterDensity = 1025.0f;
    constexpr float32 kVolume = 1.0f;
    constexpr float32 kMass = 512.5f; // Exactly half water density * volume -> equilibrium at 50% submersion.

    OceanBuoyancyConfig config{};
    config.Probes = GenerateBoxBuoyancyProbes(Vector3(0.5f, 0.5f, 0.5f), 2u, 1u, 2u, kVolume);
    config.WaterDensity = kWaterDensity;
    config.QuadraticDragCoefficient = 1.2f;
    config.LinearViscosity = 0.0f;
    config.QuadraticAngularDrag = 0.5f;
    config.LinearAngularDrag = 0.0f;
    config.AngularStabilizationStiffness = 200.0f;
    config.AngularStabilizationDamping = 20.0f;

    Transform levelPose{};
    levelPose.position = WorldPosition{0.0, 0.0, 0.0};
    std::vector<WorldPosition> probeWorld(config.Probes.size());
    std::vector<WaterSurfaceSample> samples(config.Probes.size());
    const UniformWaterPlaneSampler calmWater(0.0, {}, kWaterDensity);
    for (size_t i = 0u; i < config.Probes.size(); ++i)
        probeWorld[i] = levelPose.position + config.Probes[i].LocalOffset;
    calmWater.SampleWaterSurfaces(probeWorld, samples);

    const OceanBuoyancyResult eq = EvaluateOceanBuoyancy(levelPose,
                                                         levelPose.position,
                                                         {},
                                                         {},
                                                         kMass,
                                                         config,
                                                         probeWorld,
                                                         samples,
                                                         gravity,
                                                         kFixedDt);
    EXPECT_EQ(eq.SubmergedProbeCount, 4u);
    EXPECT_NEAR(eq.SubmergedFraction, 0.5f, 1.0e-5f);
    EXPECT_NEAR(eq.NetForce.y, kMass * 9.81f, 1.0e-2f);
    EXPECT_NEAR(eq.NetTorque.Length(), 0.0f, 1.0e-4f);

    // Quadratic drag check: doubling relative speed quadruples horizontal drag force.
    const OceanBuoyancyResult slow = EvaluateOceanBuoyancy(levelPose,
                                                           levelPose.position,
                                                           Vector3(2.0f, 0.0f, 0.0f),
                                                           {},
                                                           kMass,
                                                           config,
                                                           probeWorld,
                                                           samples,
                                                           gravity,
                                                           kFixedDt);
    const OceanBuoyancyResult fast = EvaluateOceanBuoyancy(levelPose,
                                                           levelPose.position,
                                                           Vector3(4.0f, 0.0f, 0.0f),
                                                           {},
                                                           kMass,
                                                           config,
                                                           probeWorld,
                                                           samples,
                                                           gravity,
                                                           kFixedDt);
    EXPECT_LT(slow.NetForce.x, 0.0f);
    EXPECT_NEAR(fast.NetForce.x / slow.NetForce.x, 4.0f, 1.0e-3f);

    // Angular stabilization opposes roll tilt around Z axis.
    Transform tiltedPose{};
    tiltedPose.position = WorldPosition{0.0, 0.0, 0.0};
    tiltedPose.rotation = Quaternion::FromAxisAngle(Vector3(0.0f, 0.0f, 1.0f), 0.3f);
    for (size_t i = 0u; i < config.Probes.size(); ++i)
        probeWorld[i] = tiltedPose.position + tiltedPose.rotation.Rotate(config.Probes[i].LocalOffset);
    calmWater.SampleWaterSurfaces(probeWorld, samples);
    const OceanBuoyancyResult righting = EvaluateOceanBuoyancy(tiltedPose,
                                                               tiltedPose.position,
                                                               {},
                                                               {},
                                                               kMass,
                                                               config,
                                                               probeWorld,
                                                               samples,
                                                               gravity,
                                                               kFixedDt);
    EXPECT_LT(righting.NetTorque.z, 0.0f);

    // Dynamic ECS system integration: a lighter-than-water body dropped into calm water floats near equilibrium.
    if (!IsPhysicsBackendAvailable(PhysicsBackend::Jolt))
        return;

    ScopedPhysicsWorldService service(MakeJoltSettings(true));
    PhysicsWorld& physics = PhysicsECS::PhysicsWorldService::Get();

    const ShapeHandle boxShape = physics.CreateShape(BoxShapeDef{Vector3(0.5f, 0.5f, 0.5f)});
    BodySettings bodySettings{};
    bodySettings.shape = boxShape;
    bodySettings.motionType = MotionType::Dynamic;
    bodySettings.layer = Layers::Dynamic;
    bodySettings.mass = 250.0f;
    bodySettings.position = WorldPosition{0.0, 1.5, 0.0};
    bodySettings.linearDamping = 0.0f;
    bodySettings.angularDamping = 0.0f;
    const BodyHandle bodyHandle = physics.CreateBody(bodySettings);
    ASSERT_TRUE(bodyHandle.IsValid());

    ECS::World ecsWorld;
    const ECS::EntityHandle entity = ecsWorld.CreateEntity();
    Components::PhysicsBody pb{};
    pb.body = bodyHandle;
    pb.mass = 250.0f;
    pb.initialized = true;
    ecsWorld.AddComponentImmediate<Components::PhysicsBody>(entity, pb);

    Components::BuoyancyComponent buoy{};
    buoy.Config.Probes = GenerateBoxBuoyancyProbes(Vector3(0.5f, 0.5f, 0.5f), 2u, 1u, 2u, 1.0f);
    buoy.Config.WaterDensity = kWaterDensity;
    buoy.Config.QuadraticDragCoefficient = 1.5f;
    buoy.Config.LinearViscosity = 0.8f;
    buoy.Config.QuadraticAngularDrag = 0.8f;
    buoy.Config.LinearAngularDrag = 0.5f;
    ecsWorld.AddComponentImmediate<Components::BuoyancyComponent>(entity, buoy);

    PhysicsECS::OceanBuoyancySystem system(&calmWater);
    EXPECT_STREQ(system.GetName(), "PhysicsBuoyancy");

    for (int i = 0; i < 300; ++i)
    {
        system.Update(ecsWorld, kFixedDt);
        physics.Step(kFixedDt, 4);
    }

    const WorldPosition settledPos = physics.GetBodyTransform(bodyHandle).position;
    const Vector3 settledVel = physics.GetLinearVelocity(bodyHandle);
    EXPECT_GT(settledPos.Y, -0.5);
    EXPECT_LT(settledPos.Y, 0.8);
    EXPECT_LT(std::abs(settledVel.y), 0.25f);

    const auto* telemetry = ecsWorld.GetComponent<Components::BuoyancyComponent>(entity);
    ASSERT_NE(telemetry, nullptr);
    EXPECT_GT(telemetry->SubmergedFraction, 0.1f);
    EXPECT_LT(telemetry->SubmergedFraction, 0.6f);
    EXPECT_EQ(telemetry->SubmergedProbeCount, 4u);
}

TEST(PhysicsDepthTests, ParallelBatchedQueriesMatchSequentialResultsExactly)
{
    if (!IsPhysicsBackendAvailable(PhysicsBackend::Jolt))
        GTEST_SKIP() << "Jolt backend is not built in this configuration";

    JobSystem::WorkStealingThreadPool pool(4u);
    PhysicsWorld world(MakeJoltSettings(true), &pool);

    const ShapeHandle boxShape = world.CreateShape(BoxShapeDef{Vector3(0.75f, 1.0f, 0.75f)});
    ASSERT_TRUE(boxShape.IsValid());

    uint64 nextId = 1u;
    for (int gz = 0; gz < 6; ++gz)
    {
        for (int gx = 0; gx < 6; ++gx)
        {
            BodySettings bs{};
            bs.shape = boxShape;
            bs.motionType = MotionType::Static;
            bs.layer = Layers::Static;
            bs.position = WorldPosition{gx * 2.5, 0.0, gz * 2.5};
            bs.userData = nextId++;
            ASSERT_TRUE(world.CreateBody(bs).IsValid());
        }
    }
    world.OptimizeBroadphase();

    constexpr size_t kQueryCount = 256u;
    std::vector<RayCastQuery> rays(kQueryCount);
    std::vector<SphereCastQuery> sphereCasts(kQueryCount);
    std::vector<CapsuleCastQuery> capsuleCasts(kQueryCount);
    std::vector<BoxOverlapQuery> boxOverlaps(kQueryCount);
    std::vector<SphereOverlapQuery> sphereOverlaps(kQueryCount);

    for (size_t i = 0u; i < kQueryCount; ++i)
    {
        const double x = -1.0 + static_cast<double>(i % 16u) * 0.95;
        const double z = -1.0 + static_cast<double>(i / 16u) * 0.95;
        rays[i].origin = WorldPosition{x, 5.0, z};
        rays[i].direction = Vector3(0.0f, -1.0f, 0.0f);
        rays[i].maxDistance = 12.0f;

        sphereCasts[i].origin = WorldPosition{x, 5.0, z};
        sphereCasts[i].radius = 0.35f;
        sphereCasts[i].direction = Vector3(0.0f, -1.0f, 0.0f);
        sphereCasts[i].maxDistance = 12.0f;

        capsuleCasts[i].origin = WorldPosition{x, 5.0, z};
        capsuleCasts[i].radius = 0.25f;
        capsuleCasts[i].halfHeight = 0.4f;
        capsuleCasts[i].direction = Vector3(0.0f, -1.0f, 0.0f);
        capsuleCasts[i].maxDistance = 12.0f;

        boxOverlaps[i].center = WorldPosition{x, 0.0, z};
        boxOverlaps[i].halfExtents = Vector3(1.5f, 1.5f, 1.5f);

        sphereOverlaps[i].center = WorldPosition{x, 0.0, z};
        sphereOverlaps[i].radius = 1.6f;
    }

    BatchedQueryOptions seqOpt{};
    seqOpt.ForceSequential = true;
    BatchedQueryOptions parOpt{};
    parOpt.MinBatchSize = 16u;
    parOpt.ForceSequential = false;

    std::vector<uint8> seqHits, parHits;
    std::vector<RayCastResult> seqRes, parRes;

    EXPECT_EQ(BatchedRayCast(world, rays, seqHits, seqRes, seqOpt),
              BatchedRayCast(world, rays, parHits, parRes, parOpt, &pool));
    ASSERT_EQ(seqHits, parHits);
    for (size_t i = 0u; i < kQueryCount; ++i)
        EXPECT_TRUE(RayResultsEqual(seqRes[i], parRes[i])) << "ray index=" << i;

    std::vector<std::vector<RayCastResult>> seqRayAll, parRayAll;
    EXPECT_EQ(BatchedRayCastAll(world, rays, seqRayAll, 16u, seqOpt),
              BatchedRayCastAll(world, rays, parRayAll, 16u, parOpt, &pool));
    ASSERT_EQ(seqRayAll.size(), parRayAll.size());
    for (size_t i = 0u; i < kQueryCount; ++i)
    {
        ASSERT_EQ(seqRayAll[i].size(), parRayAll[i].size());
        for (size_t j = 0u; j < seqRayAll[i].size(); ++j)
            EXPECT_TRUE(RayResultsEqual(seqRayAll[i][j], parRayAll[i][j]));
    }

    EXPECT_EQ(BatchedSphereCast(world, sphereCasts, seqHits, seqRes, seqOpt),
              BatchedSphereCast(world, sphereCasts, parHits, parRes, parOpt, &pool));
    ASSERT_EQ(seqHits, parHits);
    for (size_t i = 0u; i < kQueryCount; ++i)
        EXPECT_TRUE(RayResultsEqual(seqRes[i], parRes[i])) << "sphereCast index=" << i;

    EXPECT_EQ(BatchedCapsuleCast(world, capsuleCasts, seqHits, seqRes, seqOpt),
              BatchedCapsuleCast(world, capsuleCasts, parHits, parRes, parOpt, &pool));
    ASSERT_EQ(seqHits, parHits);
    for (size_t i = 0u; i < kQueryCount; ++i)
        EXPECT_TRUE(RayResultsEqual(seqRes[i], parRes[i])) << "capsuleCast index=" << i;

    std::vector<std::vector<OverlapResult>> seqOv, parOv;
    EXPECT_EQ(BatchedBoxOverlap(world, boxOverlaps, seqOv, 16u, seqOpt),
              BatchedBoxOverlap(world, boxOverlaps, parOv, 16u, parOpt, &pool));
    ASSERT_EQ(seqOv.size(), parOv.size());
    for (size_t i = 0u; i < kQueryCount; ++i)
    {
        ASSERT_EQ(seqOv[i].size(), parOv[i].size());
        for (size_t j = 0u; j < seqOv[i].size(); ++j)
            EXPECT_EQ(seqOv[i][j].body.Value(), parOv[i][j].body.Value());
    }

    EXPECT_EQ(BatchedSphereOverlap(world, sphereOverlaps, seqOv, 16u, seqOpt),
              BatchedSphereOverlap(world, sphereOverlaps, parOv, 16u, parOpt, &pool));
    ASSERT_EQ(seqOv.size(), parOv.size());
    for (size_t i = 0u; i < kQueryCount; ++i)
    {
        ASSERT_EQ(seqOv[i].size(), parOv[i].size());
        for (size_t j = 0u; j < seqOv[i].size(); ++j)
            EXPECT_EQ(seqOv[i][j].body.Value(), parOv[i][j].body.Value());
    }
}

TEST(PhysicsDepthTests, FractureHierarchyStrainPropagationImpulseFalloffAndIslandSleep)
{
    VoronoiFractureDesc desc{};
    desc.boundsMin = Vector3(-1.0f, 0.0f, -1.0f);
    desc.boundsMax = Vector3(1.0f, 2.0f, 1.0f);
    desc.seedCount = 8u;
    desc.randomSeed = 9001u;
    desc.baseDamageThreshold = 100.0f;
    desc.bondStrengthPerArea = 250.0f;
    desc.anchorBottomPieces = false;

    const GeometryCollectionAsset asset = BuildVoronoiBoxCollection(desc);
    ASSERT_GE(asset.pieces.size(), 6u);
    ASSERT_FALSE(asset.edges.empty());

    // Find a piece with at least one unbroken neighbor edge.
    const uint32 targetPiece = asset.edges[0].pieceA;
    const uint32 neighborPiece = asset.edges[0].pieceB;

    GeometryCollectionInstance instance;
    instance.Initialize(asset, Transform{}, nullptr);

    FractureClusterConfig config{};
    config.StrainPropagationFactor = 0.5f;
    config.EdgeStrainDecay = 0.5f;
    config.MaxPropagationHops = 2u;
    config.ImpulseFalloffPower = 2.0f;
    config.SleepLinearSpeedThreshold = 0.1f;
    config.SleepAngularSpeedThreshold = 0.1f;
    config.SleepStabilityDuration = 0.75f;
    config.AutoSleepDebris = true;
    instance.SetClusterConfig(config);

    // Build a two-level cluster hierarchy: leaf cluster 10 -> root cluster 0.
    instance.AssignPieceCluster(targetPiece, 10u, 0u, 1u, 15.0f);
    instance.AssignPieceCluster(neighborPiece, 10u, 0u, 1u, 15.0f);

    // Sub-threshold impact on targetPiece propagates strain to neighbor and breaks leaf cluster 10 -> propagates to root 0.
    (void)instance.ApplyImpactStrain(targetPiece, 25.0f, Vector3{});
    const auto& piecesAfterImpact = instance.GetRuntimePieces();
    EXPECT_GT(piecesAfterImpact[targetPiece].accumulatedStrain, 25.0f);
    EXPECT_GT(piecesAfterImpact[neighborPiece].accumulatedStrain, 0.0f);

    const FractureClusterRuntime* leaf = instance.GetClusterRuntime(10u);
    const FractureClusterRuntime* root = instance.GetClusterRuntime(0u);
    ASSERT_NE(leaf, nullptr);
    ASSERT_NE(root, nullptr);
    EXPECT_TRUE(leaf->broken);
    EXPECT_GT(root->accumulatedStrain, 0.0f);

    // Detach shards with a strong radial blast and verify quadratic radial impulse falloff.
    const Vector3 origin = asset.pieces[targetPiece].centroid;
    const uint32 detached = instance.ApplyRadialStrain(origin, 5.0f, 400.0f, 100.0f);
    EXPECT_GT(detached, 0u);
    ASSERT_GE(instance.GetDetachedPieceCount(), 2u);

    // Pick closest and farthest detached pieces from origin and compare applied radial impulse deltas.
    uint32 nearIdx = 0u;
    uint32 farIdx = 0u;
    float32 minDist = 1.0e9f;
    float32 maxDist = -1.0f;
    for (const FracturePieceRuntime& p : instance.GetRuntimePieces())
    {
        if (p.state != FracturePieceState::DetachedDynamic)
            continue;
        const float32 d = (asset.pieces[p.pieceIndex].centroid - origin).Length();
        if (d < minDist)
        {
            minDist = d;
            nearIdx = p.pieceIndex;
        }
        if (d > maxDist)
        {
            maxDist = d;
            farIdx = p.pieceIndex;
        }
    }
    ASSERT_NE(nearIdx, farIdx);

    // Reset velocities and test ApplyRadialImpulse attenuation.
    for (const FracturePieceRuntime& p : instance.GetRuntimePieces())
    {
        if (p.state == FracturePieceState::DetachedDynamic)
            instance.SetPieceVelocityForSimulation(p.pieceIndex, {}, {});
    }

    constexpr float32 kBlastRadius = 5.0f;
    const uint32 hitCount = instance.ApplyRadialImpulse(origin, kBlastRadius, 50.0f);
    EXPECT_GE(hitCount, 2u);
    const float32 nearMomentum = instance.GetRuntimePieces()[nearIdx].cachedLinearVelocity.Length() *
                                 instance.GetRuntimePieces()[nearIdx].mass;
    const float32 farMomentum = instance.GetRuntimePieces()[farIdx].cachedLinearVelocity.Length() *
                                instance.GetRuntimePieces()[farIdx].mass;
    EXPECT_GT(nearMomentum, farMomentum);

    // Deterministic 3-piece anchored asset: breaking bond (0, 1) detaches {1, 2} together as one shared debris island.
    GeometryCollectionAsset islandAsset{};
    islandAsset.density = 1000.0f;
    islandAsset.baseDamageThreshold = 500.0f;
    islandAsset.pieces.resize(3u);
    islandAsset.pieces[0].centroid = Vector3(0.0f, 0.0f, 0.0f);
    islandAsset.pieces[0].volume = 1.0f;
    islandAsset.pieces[1].centroid = Vector3(0.0f, 1.0f, 0.0f);
    islandAsset.pieces[1].volume = 1.0f;
    islandAsset.pieces[2].centroid = Vector3(0.0f, 2.0f, 0.0f);
    islandAsset.pieces[2].volume = 1.0f;
    islandAsset.anchoredFlags = {1u, 0u, 0u};
    islandAsset.edges = {
        FractureConnectivityEdge{0u, 1u, 1.0f, 10.0f, false},
        FractureConnectivityEdge{1u, 2u, 1.0f, 1000.0f, false},
    };

    GeometryCollectionInstance islandInstance;
    islandInstance.Initialize(islandAsset, Transform{}, nullptr);
    islandInstance.SetClusterConfig(config);

    // Apply strain just strong enough to break bond (0, 1) while keeping bond (1, 2) intact.
    const uint32 islandDetached = islandInstance.ApplyImpactStrain(0u, 30.0f, Vector3{});
    ASSERT_EQ(islandDetached, 2u);
    const uint32 sharedIslandId = islandInstance.GetRuntimePieces()[1].debrisIslandId;
    EXPECT_EQ(sharedIslandId, islandInstance.GetRuntimePieces()[2].debrisIslandId);

    // One moving member keeps the entire shared debris island awake.
    islandInstance.SetPieceVelocityForSimulation(1u, Vector3(0.5f, 0.0f, 0.0f), {});
    islandInstance.SetPieceVelocityForSimulation(2u, {}, {});
    EXPECT_EQ(islandInstance.UpdateDebrisSleep(1.0f), 0u);
    EXPECT_FALSE(islandInstance.GetRuntimePieces()[1].sleeping);
    EXPECT_FALSE(islandInstance.GetRuntimePieces()[2].sleeping);

    // Once both settle, the island remains awake before SleepStabilityDuration, then sleeps atomically after.
    islandInstance.SetPieceVelocityForSimulation(1u, {}, {});
    EXPECT_EQ(islandInstance.UpdateDebrisSleep(0.4f), 0u);
    EXPECT_EQ(islandInstance.GetSleepingPieceCount(), 0u);

    const uint32 slept = islandInstance.UpdateDebrisSleep(0.45f);
    EXPECT_EQ(slept, 2u);
    EXPECT_EQ(islandInstance.GetSleepingPieceCount(), 2u);

    // Waking the island wakes every member piece together.
    islandInstance.WakeDebrisIsland(sharedIslandId);
    EXPECT_EQ(islandInstance.GetSleepingPieceCount(), 0u);
}
