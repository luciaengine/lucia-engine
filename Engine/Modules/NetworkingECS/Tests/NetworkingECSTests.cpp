#include "Components/Transform.h"
#include "ECS/Systems.h"
#include "ECS/ECSTemplates.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "Networking/NetworkSession.h"
#include "NetworkingECS/Components/NetIdentity.h"
#include "NetworkingECS/Components/ReplicatedState.h"
#include "NetworkingECS/Components/ReplicatedTransform.h"
#include "NetworkingECS/NetworkPhysicsRollbackBridge.h"
#include "NetworkingECS/NetworkWorldService.h"
#include "NetworkingECS/Systems/NetworkReplicationSystem.h"
#include "Physics/PhysicsBackend.h"
#include "Physics/PhysicsShapes.h"
#include "Physics/PhysicsWorld.h"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Networking;
using namespace GameEngine::NetworkingECS;

TEST(NetworkingECSTest, HostToClientReplicationAndDespawn)
{
    ECS::World hostWorld;
    ECS::World clientWorld;
    ECS::SystemManager hostSystems;
    ECS::SystemManager clientSystems;
    hostSystems.SetRunPlayOnlySystems(true);
    clientSystems.SetRunPlayOnlySystems(true);

    NetworkSession hostSession;
    NetworkSession clientSession;

    NetworkSessionConfig hostCfg{};
    hostCfg.Role = NetworkRole::Host;
    hostCfg.Transport = NetworkTransportKind::Loopback;
    hostCfg.Port = 28910u;
    hostCfg.TickRateHz = 60u;
    ASSERT_TRUE(hostSession.StartHost(hostCfg));

    NetworkSessionConfig clientCfg{};
    clientCfg.Role = NetworkRole::Client;
    clientCfg.Transport = NetworkTransportKind::Loopback;
    clientCfg.Port = 28910u;
    clientCfg.ConnectAddress = "loopback://127.0.0.1:28910";
    clientCfg.TickRateHz = 60u;
    ASSERT_TRUE(clientSession.Connect(clientCfg));

    NetworkWorldService::RegisterWorldSession(hostWorld, &hostSession);
    NetworkWorldService::RegisterWorldSession(clientWorld, &clientSession);
    EXPECT_TRUE(NetworkWorldService::EnsureNetworkingSystemsRegistered(hostSystems));
    EXPECT_TRUE(NetworkWorldService::EnsureNetworkingSystemsRegistered(clientSystems));
    // Calling a second time must remain idempotent.
    EXPECT_FALSE(NetworkWorldService::EnsureNetworkingSystemsRegistered(hostSystems));

    // Complete handshake before spawning replicated ECS entity.
    for (int i = 0; i < 6; ++i)
    {
        hostSession.StepNetworkTick();
        clientSession.StepNetworkTick();
    }
    ASSERT_EQ(1u, hostSession.PeerCount());

    ECS::EntityHandle hostEntity = hostWorld.CreateEntity();
    const Components::Transform startTx = Components::Transform::FromTRS(
        Mathematics::WorldPosition{10.0, 2.0, -3.0},
        Mathematics::Quaternion::Identity(),
        Mathematics::Vector3(1.0f, 1.0f, 1.0f));
    hostWorld.AddComponentImmediate<Components::Transform>(hostEntity, startTx);

    NetIdentity netId{};
    netId.AlwaysRelevant = true;
    netId.ArchetypeHash = 0x11223344u;
    hostWorld.AddComponentImmediate<NetIdentity>(hostEntity, netId);

    ReplicatedTransform replTx{};
    replTx.InterpolationSpeed = 0.0f; // Immediate snap on client for deterministic assertion.
    hostWorld.AddComponentImmediate<ReplicatedTransform>(hostEntity, replTx);

    ReplicatedState state{};
    ASSERT_TRUE(state.SetBytes(std::array<uint8, 3>{99u, 77u, 55u}));
    hostWorld.AddComponentImmediate<ReplicatedState>(hostEntity, state);

    for (int i = 0; i < 8; ++i)
    {
        hostSystems.Update(hostWorld, 1.0f / 60.0f);
        hostSession.StepNetworkTick();
        clientSession.StepNetworkTick();
        clientSystems.Update(clientWorld, 1.0f / 60.0f);
    }

    const auto* assignedId = hostWorld.GetComponent<NetIdentity>(hostEntity);
    ASSERT_NE(assignedId, nullptr);
    ASSERT_NE(assignedId->NetId, 0ull);
    const uint64 replicatedNetId = assignedId->NetId;

    int clientMatchCount = 0;
    ECS::EntityHandle clientProxy{};
    clientWorld.Query<ECS::Read<NetIdentity>, ECS::Read<Components::Transform>>().Each(
        [&](ECS::EntityHandle e, const NetIdentity& id, const Components::Transform& tx)
        {
            if (id.NetId == replicatedNetId)
            {
                ++clientMatchCount;
                clientProxy = e;
                EXPECT_NEAR(10.0, tx.Position.X, 1e-3);
                EXPECT_NEAR(2.0, tx.Position.Y, 1e-3);
                EXPECT_NEAR(-3.0, tx.Position.Z, 1e-3);
            }
        });
    ASSERT_EQ(1, clientMatchCount);

    const auto* clientState = clientWorld.GetComponent<ReplicatedState>(clientProxy);
    ASSERT_NE(clientState, nullptr);
    EXPECT_EQ(3u, clientState->PayloadSize);
    EXPECT_EQ(99u, clientState->Payload[0]);
    EXPECT_EQ(77u, clientState->Payload[1]);
    EXPECT_EQ(55u, clientState->Payload[2]);

    auto* hostIdentity = hostWorld.GetComponentForWrite<NetIdentity>(hostEntity);
    ASSERT_NE(hostIdentity, nullptr);
    hostIdentity->OwnerPeerId = clientSession.LocalPeerId();
    hostIdentity->ArchetypeHash = 22u;
    hostIdentity->AlwaysRelevant = false;

    auto* hostState = hostWorld.GetComponentForWrite<ReplicatedState>(hostEntity);
    ASSERT_NE(hostState, nullptr);
    ASSERT_TRUE(hostState->SetBytes({}));
    const uint32 clearedVersion = hostState->Version;

    // Move entity on Host and verify Client interpolates to updated coordinates.
    if (auto* hostTx = hostWorld.GetComponentForWrite<Components::Transform>(hostEntity))
        hostTx->Position = Mathematics::WorldPosition{14.5, 6.0, 1.5};

    for (int i = 0; i < 32; ++i)
    {
        hostSystems.Update(hostWorld, 1.0f / 60.0f);
        hostSession.StepNetworkTick();
        clientSession.StepNetworkTick();
        clientSystems.Update(clientWorld, 1.0f / 60.0f);
    }

    const auto* clientTx = clientWorld.GetComponent<Components::Transform>(clientProxy);
    ASSERT_NE(clientTx, nullptr);
    EXPECT_NEAR(14.5, clientTx->Position.X, 1e-2);
    EXPECT_NEAR(6.0, clientTx->Position.Y, 1e-2);

    const auto* clientIdentity = clientWorld.GetComponent<NetIdentity>(clientProxy);
    ASSERT_NE(clientIdentity, nullptr);
    EXPECT_EQ(clientIdentity->OwnerPeerId, clientSession.LocalPeerId());
    EXPECT_TRUE(clientIdentity->IsLocallyOwned);
    EXPECT_EQ(clientIdentity->ArchetypeHash, 22u);
    EXPECT_FALSE(clientIdentity->AlwaysRelevant);

    clientState = clientWorld.GetComponent<ReplicatedState>(clientProxy);
    ASSERT_NE(clientState, nullptr);
    EXPECT_TRUE(clientState->Bytes().empty());
    EXPECT_EQ(clientState->Version, clearedVersion);
    EXPECT_FALSE(clientState->Dirty);

    // Destroy on Host and verify Client tears down proxy entity.
    hostWorld.DestroyEntityImmediate(hostEntity);
    for (int i = 0; i < 8; ++i)
    {
        hostSystems.Update(hostWorld, 1.0f / 60.0f);
        hostSession.StepNetworkTick();
        clientSession.StepNetworkTick();
        clientSystems.Update(clientWorld, 1.0f / 60.0f);
    }

    int remaining = 0;
    clientWorld.Query<ECS::Read<NetIdentity>>().Each([&](ECS::EntityHandle, const NetIdentity& id)
    {
        if (id.NetId == replicatedNetId)
            ++remaining;
    });
    EXPECT_EQ(0, remaining);

    NetworkWorldService::UnregisterWorldSession(clientWorld);
    NetworkWorldService::UnregisterWorldSession(hostWorld);
    clientSession.Stop();
    hostSession.Stop();
}

TEST(NetworkingECSTest, PhysicsRollbackBridgeReconcilesBothBackends)
{
    const std::array<Physics::PhysicsBackend, 2> backends = {
        Physics::PhysicsBackend::Jolt,
        Physics::PhysicsBackend::Box3D,
    };

    for (Physics::PhysicsBackend backend : backends)
    {
        SCOPED_TRACE(backend == Physics::PhysicsBackend::Jolt ? "Jolt" : "Box3D");

        Physics::PhysicsWorldSettings worldSettings{};
        worldSettings.backend = backend;
        worldSettings.numThreads = 1;
        worldSettings.fixedTimeStep = 1.0f / 60.0f;

        Physics::PhysicsWorld authPhysics(worldSettings, nullptr);
        Physics::PhysicsWorld clientPhysics(worldSettings, nullptr);

        const Physics::ShapeDefinition boxDef = Physics::BoxShapeDef{Mathematics::Vector3(0.5f, 0.5f, 0.5f)};
        const Physics::ShapeHandle authShape = authPhysics.CreateShape(boxDef);
        const Physics::ShapeHandle clientShape = clientPhysics.CreateShape(boxDef);
        ASSERT_TRUE(authPhysics.IsShapeValid(authShape));
        ASSERT_TRUE(clientPhysics.IsShapeValid(clientShape));

        Physics::BodySettings bodySettings{};
        bodySettings.motionType = Physics::MotionType::Dynamic;
        bodySettings.shape = authShape;
        bodySettings.position = Mathematics::WorldPosition{0.0, 20.0, 0.0};
        bodySettings.linearVelocity = Mathematics::Vector3(3.0f, 0.0f, 0.0f);
        bodySettings.linearDamping = 0.0f;
        bodySettings.angularDamping = 0.0f;
        bodySettings.allowSleep = false;

        const Physics::BodyHandle authBody = authPhysics.CreateBody(bodySettings);
        bodySettings.shape = clientShape;
        const Physics::BodyHandle clientBody = clientPhysics.CreateBody(bodySettings);
        ASSERT_TRUE(authPhysics.IsBodyValid(authBody));
        ASSERT_TRUE(clientPhysics.IsBodyValid(clientBody));

        NetworkPhysicsRollbackBridge authBridge(64u);
        NetworkPhysicsRollbackBridge clientBridge(64u);

        const std::array<RollbackBodyBinding, 1> authBindings{{{42ull, authBody}}};
        const std::array<RollbackBodyBinding, 1> clientBindings{{{42ull, clientBody}}};

        constexpr float32 kDt = 1.0f / 60.0f;
        PhysicsWorldSnapshot authSnapTick5{};

        for (uint32 tick = 1u; tick <= 10u; ++tick)
        {
            if (tick == 5u)
            {
                // Corrupt client body at tick 5 to induce prediction divergence.
                Physics::Transform wrongTx{};
                wrongTx.position = Mathematics::WorldPosition{9.0, 30.0, -5.0};
                wrongTx.rotation = Mathematics::Quaternion::Identity();
                clientPhysics.SetBodyTransform(clientBody, wrongTx, Physics::ActivationMode::Activate);
                clientPhysics.SetLinearVelocity(clientBody, Mathematics::Vector3(0.0f, 0.0f, 0.0f));
            }

            authPhysics.Step(kDt);
            clientPhysics.Step(kDt);

            const PhysicsWorldSnapshot authSnap = authBridge.CaptureSnapshot(authPhysics, tick, authBindings);
            clientBridge.CaptureSnapshot(clientPhysics, tick, clientBindings);
            if (tick == 5u)
                authSnapTick5 = authSnap;
        }

        const Physics::Transform authFinal = authPhysics.GetBodyTransform(authBody);
        const Physics::Transform divergedFinal = clientPhysics.GetBodyTransform(clientBody);
        EXPECT_GT(std::abs(authFinal.position.X - divergedFinal.position.X), 1.0);

        const RollbackReconcileResult reconcile = clientBridge.ReconcileAndResimulate(
            clientPhysics,
            authSnapTick5,
            10u,
            kDt,
            0.01f,
            clientBindings);

        EXPECT_TRUE(reconcile.Corrected);
        EXPECT_EQ(5u, reconcile.ResimulatedTicks);
        EXPECT_GT(reconcile.MaxPositionError, 1.0f);

        const Physics::Transform reconciledFinal = clientPhysics.GetBodyTransform(clientBody);
        const Mathematics::Vector3 authVel = authPhysics.GetLinearVelocity(authBody);
        const Mathematics::Vector3 clientVel = clientPhysics.GetLinearVelocity(clientBody);

        EXPECT_NEAR(authFinal.position.X, reconciledFinal.position.X, 1e-2);
        EXPECT_NEAR(authFinal.position.Y, reconciledFinal.position.Y, 1e-2);
        EXPECT_NEAR(authFinal.position.Z, reconciledFinal.position.Z, 1e-2);
        EXPECT_NEAR(authVel.x, clientVel.x, 1e-2f);
        EXPECT_NEAR(authVel.y, clientVel.y, 1e-2f);

        clientPhysics.DestroyBody(clientBody);
        clientPhysics.DestroyShape(clientShape);
        authPhysics.DestroyBody(authBody);
        authPhysics.DestroyShape(authShape);
    }
}

TEST(NetworkingECSTest, RestartHostRestoresExistingReplicatedEntity)
{
    ECS::World world;
    ECS::SystemManager systems;
    systems.SetRunPlayOnlySystems(true);
    NetworkSession session;
    NetworkSessionConfig config{};
    config.Role = NetworkRole::Host;
    config.Transport = NetworkTransportKind::Loopback;
    config.Port = 28927u;
    ASSERT_TRUE(session.StartHost(config));
    NetworkWorldService::RegisterWorldSession(world, &session);
    NetworkWorldService::EnsureNetworkingSystemsRegistered(systems);
    const auto entity = world.CreateEntity();
    world.AddComponentImmediate<Components::Transform>(entity, Components::Transform{});
    world.AddComponentImmediate<NetIdentity>(entity, NetIdentity{});
    world.AddComponentImmediate<ReplicatedTransform>(entity, ReplicatedTransform{});
    systems.Update(world, 1.0f / 60.0f);
    const uint64 id = world.GetComponent<NetIdentity>(entity)->NetId;
    EXPECT_NE(session.FindEntity(id), nullptr);
    session.Stop();
    EXPECT_TRUE(session.StartHost(config));
    systems.Update(world, 1.0f / 60.0f);
    EXPECT_NE(session.FindEntity(id), nullptr);
    NetworkWorldService::UnregisterWorldSession(world);
}

TEST(NetworkingECSTest, LargeWorldPositionPredictionReconciliationAndLagHistory)
{
    ECS::World hostWorld;
    ECS::World clientWorld;
    ECS::SystemManager hostSystems;
    ECS::SystemManager clientSystems;
    hostSystems.SetRunPlayOnlySystems(true);
    clientSystems.SetRunPlayOnlySystems(true);

    NetworkSession hostSession;
    NetworkSession clientSession;
    NetworkSessionConfig hostCfg{};
    hostCfg.Role = NetworkRole::Host;
    hostCfg.Transport = NetworkTransportKind::Loopback;
    hostCfg.Port = 28945u;
    hostCfg.TickRateHz = 60u;
    ASSERT_TRUE(hostSession.StartHost(hostCfg));

    NetworkSessionConfig clientCfg{};
    clientCfg.Role = NetworkRole::Client;
    clientCfg.Transport = NetworkTransportKind::Loopback;
    clientCfg.Port = 28945u;
    clientCfg.ConnectAddress = "loopback://127.0.0.1:28945";
    clientCfg.TickRateHz = 60u;
    ASSERT_TRUE(clientSession.Connect(clientCfg));

    NetworkWorldService::RegisterWorldSession(hostWorld, &hostSession);
    NetworkWorldService::RegisterWorldSession(clientWorld, &clientSession);

    auto hostSystem = std::make_unique<NetworkReplicationSystem>();
    LagCompensationHistory lagHistory(LagCompConfig{0.5, 32u});
    hostSystem->SetLagCompensationHistory(&lagHistory);
    hostSystems.InstallSystem(std::move(hostSystem),
                              ECS::SystemManager::kAppendSystem,
                              NetworkReplicationSystem::Cadence,
                              NetworkReplicationSystem::Time,
                              NetworkReplicationSystem::RunsIn);

    auto clientSystem = std::make_unique<NetworkReplicationSystem>();
    NetworkReplicationSystem* clientSystemPtr = clientSystem.get();
    clientSystem->SetFixedSimulationStep(1.0f / 60.0f);
    clientSystem->SetPredictionSimulator(
        [](const PredictedEntityState& prev, const SimInputFrame& input, float32 dt) {
            PredictedEntityState next = prev;
            next.Tick = input.Tick;
            next.Position = prev.Position + Mathematics::Vector3(input.MoveX * 6.0f * dt, 0.0f, 0.0f);
            return next;
        });
    clientSystems.InstallSystem(std::move(clientSystem),
                                ECS::SystemManager::kAppendSystem,
                                NetworkReplicationSystem::Cadence,
                                NetworkReplicationSystem::Time,
                                NetworkReplicationSystem::RunsIn);

    for (int i = 0; i < 6; ++i)
    {
        hostSession.StepNetworkTick();
        clientSession.StepNetworkTick();
    }

    const Mathematics::WorldPosition farPos{1.0e8, 2.0, -5.0e7};
    ECS::EntityHandle hostEntity = hostWorld.CreateEntity();
    hostWorld.AddComponentImmediate<Components::Transform>(
        hostEntity,
        Components::Transform::FromTRS(farPos, Mathematics::Quaternion::Identity(),
                                       Mathematics::Vector3(1.0f, 1.0f, 1.0f)));
    NetIdentity hostId{};
    hostId.AlwaysRelevant = true;
    hostId.OwnerPeerId = clientSession.LocalPeerId();
    hostWorld.AddComponentImmediate<NetIdentity>(hostEntity, hostId);
    ReplicatedTransform hostRepl{};
    hostRepl.InterpolationSpeed = 0.0f;
    hostWorld.AddComponentImmediate<ReplicatedTransform>(hostEntity, hostRepl);
    ReplicatedState hostState{};
    ASSERT_TRUE(hostState.SetBytes(std::array<uint8, 1>{1u}));
    hostWorld.AddComponentImmediate<ReplicatedState>(hostEntity, hostState);

    for (int i = 0; i < 8; ++i)
    {
        hostSystems.Update(hostWorld, 1.0f / 60.0f);
        hostSession.StepNetworkTick();
        clientSession.StepNetworkTick();
        clientSystems.Update(clientWorld, 1.0f / 60.0f);
    }

    EXPECT_GT(lagHistory.FrameCount(), 0u);
    const uint64 netId = hostWorld.GetComponent<NetIdentity>(hostEntity)->NetId;

    bool foundClient = false;
    ECS::EntityHandle clientEntity{};
    clientWorld.Query<ECS::Read<NetIdentity>>().Each([&](ECS::EntityHandle e, const NetIdentity& id) {
        if (id.NetId == netId)
        {
            foundClient = true;
            clientEntity = e;
        }
    });
    ASSERT_TRUE(foundClient);
    const auto* clientTx = clientWorld.GetComponent<Components::Transform>(clientEntity);
    ASSERT_NE(clientTx, nullptr);
    EXPECT_NEAR(clientTx->Position.X, farPos.X, 1.0e-3);
    EXPECT_NEAR(clientTx->Position.Z, farPos.Z, 1.0e-3);

    // Switch client proxy to ClientPredicted, seed divergent prediction history, and reconcile.
    clientWorld.GetComponentForWrite<NetIdentity>(clientEntity)->Authority = NetAuthority::ClientPredicted;
    PredictedEntityState badPred{};
    badPred.Tick = 2u;
    badPred.Position = farPos + Mathematics::Vector3(2.0f, 0.0f, 0.0f);
    clientSystemPtr->RecordPredictedEntityState(netId, badPred);
    SimInputFrame unacked{};
    unacked.Tick = 3u;
    unacked.MoveX = 1.0f;
    clientSystemPtr->SubmitPredictedInput(netId, unacked);

    // Advance host StateVersion to 2 and move sub-centimeter distance (0.25 m).
    if (auto* tx = hostWorld.GetComponentForWrite<Components::Transform>(hostEntity))
        tx->Position = farPos + Mathematics::Vector3(0.25f, 0.0f, 0.0f);
    hostWorld.GetComponentForWrite<ReplicatedState>(hostEntity)->SetBytes(std::array<uint8, 1>{2u});

    for (int i = 0; i < 8; ++i)
    {
        hostSystems.Update(hostWorld, 1.0f / 60.0f);
        hostSession.StepNetworkTick();
        clientSession.StepNetworkTick();
        clientSystems.Update(clientWorld, 1.0f / 60.0f);
    }

    const PredictionReconciler* reconciler = clientSystemPtr->FindReconciler(netId);
    ASSERT_NE(reconciler, nullptr);
    EXPECT_EQ(reconciler->LastAckedTick(), 2u);
    EXPECT_NEAR(clientWorld.GetComponent<ReplicatedTransform>(clientEntity)->TargetPosition.x,
                static_cast<float32>(farPos.X + 0.35), 1.0e-1f);
    const auto* reconciledAt3 = reconciler->FindPredictedState(3u);
    ASSERT_NE(reconciledAt3, nullptr);
    EXPECT_NEAR(reconciledAt3->Position.X - farPos.X, 0.35, 1.0e-3);

    NetworkWorldService::UnregisterWorldSession(clientWorld);
    NetworkWorldService::UnregisterWorldSession(hostWorld);
    clientSession.Stop();
    hostSession.Stop();
}
