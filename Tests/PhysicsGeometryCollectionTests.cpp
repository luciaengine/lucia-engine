#include "Physics/GeometryCollection.h"
#include "Physics/PhysicsShapes.h"
#include "Physics/PhysicsWorld.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Physics;

namespace
{

TEST(PhysicsGeometryCollectionTests, VoronoiBoxFractureConservesTotalVolumeAndBuildsConnectivity)
{
    VoronoiFractureDesc desc{};
    desc.boundsMin = Vector3(-0.5f, 0.0f, -0.5f);
    desc.boundsMax = Vector3(0.5f, 1.0f, 0.5f);
    desc.seedCount = 12u;
    desc.randomSeed = 4242u;

    const GeometryCollectionAsset asset = BuildVoronoiBoxCollection(desc);
    EXPECT_EQ(asset.pieces.size(), 12u);
    EXPECT_NEAR(asset.TotalVolume(), 1.0f, 1e-3f);
    EXPECT_GE(asset.edges.size(), 12u);

    for (const FractureConnectivityEdge& edge : asset.edges)
    {
        EXPECT_GT(edge.contactArea, 0.0f);
        EXPECT_GT(edge.maxStrain, 0.0f);
        EXPECT_LT(edge.pieceA, edge.pieceB);
    }
}

TEST(PhysicsGeometryCollectionTests, RadialStrainThresholdsPreserveIntactAndFractureOnBlast)
{
    VoronoiFractureDesc desc{};
    desc.boundsMin = Vector3(-0.5f, 0.0f, -0.5f);
    desc.boundsMax = Vector3(0.5f, 1.0f, 0.5f);
    desc.seedCount = 8u;
    desc.randomSeed = 77u;
    desc.baseDamageThreshold = 100.0f;
    desc.bondStrengthPerArea = 250.0f;

    const GeometryCollectionAsset asset = BuildVoronoiBoxCollection(desc);
    Transform root{};
    root.position = WorldPosition::FromVector3(Vector3(0.0f, 0.0f, 0.0f));

    GeometryCollectionInstance instance;
    instance.Initialize(asset, root, nullptr);
    EXPECT_EQ(instance.GetIntactPieceCount(), asset.pieces.size());
    EXPECT_EQ(instance.GetDetachedPieceCount(), 0u);

    // Sub-threshold impulse leaves all pieces intact.
    const uint32 subThresholdDetached = instance.ApplyRadialStrain(Vector3(0.0f, 0.5f, 0.0f), 1.5f, 5.0f);
    EXPECT_EQ(subThresholdDetached, 0u);
    EXPECT_EQ(instance.GetDetachedPieceCount(), 0u);

    // High blast shatters multiple shards and breaks bonds.
    const uint32 blastDetached = instance.ApplyRadialStrain(Vector3(0.0f, 0.5f, 0.0f), 1.5f, 250.0f);
    EXPECT_GT(blastDetached, 0u);
    EXPECT_EQ(instance.GetDetachedPieceCount(), blastDetached);
}

TEST(PhysicsGeometryCollectionTests, AnchorSupportLossDetachesUnsupportedUpperIsland)
{
    // Hand-built 3-piece vertical pillar: piece 0 (anchored base) -> piece 1 (mid) -> piece 2 (top).
    GeometryCollectionAsset asset{};
    asset.baseDamageThreshold = 100.0f;
    asset.density = 2400.0f;

    auto makeUnitCubeShard = [](const Vector3& center)
    {
        FracturePieceMesh mesh{};
        mesh.centroid = center;
        mesh.halfExtents = Vector3(0.25f, 0.25f, 0.25f);
        mesh.volume = 0.125f;
        mesh.vertices = {
            {-0.25f, -0.25f, -0.25f},
            { 0.25f, -0.25f, -0.25f},
            { 0.25f,  0.25f, -0.25f},
            {-0.25f,  0.25f, -0.25f},
            {-0.25f, -0.25f,  0.25f},
            { 0.25f, -0.25f,  0.25f},
            { 0.25f,  0.25f,  0.25f},
            {-0.25f,  0.25f,  0.25f},
        };
        return mesh;
    };

    asset.pieces = {
        makeUnitCubeShard(Vector3(0.0f, 0.25f, 0.0f)),
        makeUnitCubeShard(Vector3(0.0f, 0.75f, 0.0f)),
        makeUnitCubeShard(Vector3(0.0f, 1.25f, 0.0f)),
    };
    asset.anchoredFlags = {1u, 0u, 0u};
    asset.edges = {
        FractureConnectivityEdge{0u, 1u, 0.25f, 40.0f, false},
        FractureConnectivityEdge{1u, 2u, 0.25f, 200.0f, false},
    };

    GeometryCollectionInstance instance;
    Transform root{};
    instance.Initialize(asset, root, nullptr);
    ASSERT_TRUE(instance.HasAnchoredSupport());

    // Damage only the weak lower joint (piece 1 -> exceeds edge(0,1) maxStrain 40).
    // Piece 2 received zero direct strain, yet losing its path to anchored piece 0 detaches BOTH 1 and 2!
    const uint32 detached = instance.ApplyImpactStrain(1u, 120.0f, Vector3(0.0f, 0.0f, 0.0f));
    EXPECT_EQ(detached, 2u);
    EXPECT_EQ(instance.GetDetachedPieceCount(), 2u);
    EXPECT_EQ(instance.GetRuntimePieces()[0].state, FracturePieceState::Anchored);
    EXPECT_EQ(instance.GetRuntimePieces()[1].state, FracturePieceState::DetachedDynamic);
    EXPECT_EQ(instance.GetRuntimePieces()[2].state, FracturePieceState::DetachedDynamic);
}

TEST(PhysicsGeometryCollectionTests, DetachedPiecesSpawnDynamicJoltBodiesAndFallUnderGravity)
{
    PhysicsWorldSettings settings{};
    settings.numThreads = 1;
    settings.maxBodies = 256u;
    settings.maxBodyPairs = 256u;
    settings.maxContactConstraints = 256u;
    settings.tempAllocatorBytes = 8u * 1024u * 1024u;
    PhysicsWorld world(settings, nullptr);

    // Static ground plane at y = 0.
    PlaneShapeDef groundPlane{};
    groundPlane.normal = Vector3(0.0f, 1.0f, 0.0f);
    groundPlane.d = 0.0f;
    groundPlane.halfExtent = 50.0f;
    BodySettings groundSettings{};
    groundSettings.shape = world.CreateShape(groundPlane);
    groundSettings.motionType = MotionType::Static;
    groundSettings.layer = Layers::Static;
    const BodyHandle groundBody = world.CreateBody(groundSettings);
    ASSERT_TRUE(groundBody.IsValid());

    VoronoiFractureDesc desc{};
    desc.boundsMin = Vector3(-0.5f, 0.0f, -0.5f);
    desc.boundsMax = Vector3(0.5f, 1.0f, 0.5f);
    desc.seedCount = 6u;
    desc.randomSeed = 9001u;
    desc.baseDamageThreshold = 40.0f;
    desc.bondStrengthPerArea = 80.0f;

    const GeometryCollectionAsset asset = BuildVoronoiBoxCollection(desc);
    Transform spawnTransform{};
    spawnTransform.position = WorldPosition::FromVector3(Vector3(0.0f, 4.0f, 0.0f));

    GeometryCollectionInstance instance;
    instance.Initialize(asset, spawnTransform, &world);

    const uint32 detached = instance.ApplyRadialStrain(Vector3(0.0f, 4.5f, 0.0f), 2.5f, 200.0f, 150.0f);
    ASSERT_GT(detached, 0u);

    std::vector<Transform> beforeStep;
    instance.SyncTransformsFromPhysics(beforeStep);

    for (int step = 0; step < 30; ++step)
        world.Step(1.0f / 60.0f);

    std::vector<Transform> afterStep;
    instance.SyncTransformsFromPhysics(afterStep);

    uint32 fallenDynamicCount = 0u;
    for (uint32 i = 0u; i < static_cast<uint32>(instance.GetRuntimePieces().size()); ++i)
    {
        if (instance.GetRuntimePieces()[i].state == FracturePieceState::DetachedDynamic)
        {
            EXPECT_TRUE(instance.GetRuntimePieces()[i].body.IsValid());
            if (afterStep[i].position.Y < beforeStep[i].position.Y - 0.5)
                ++fallenDynamicCount;
        }
    }
    EXPECT_EQ(fallenDynamicCount, detached);

    instance.Shutdown();
    world.DestroyBody(groundBody);
    world.DestroyShape(groundSettings.shape);
}

TEST(PhysicsGeometryCollectionTests, DetachedPiecesSpawnDynamicBox3DBodiesAndFallUnderGravity)
{
    ASSERT_TRUE(IsPhysicsBackendAvailable(PhysicsBackend::Box3D));

    PhysicsWorldSettings settings{};
    settings.backend = PhysicsBackend::Box3D;
    settings.numThreads = 1;
    settings.maxBodies = 256u;
    settings.maxBodyPairs = 256u;
    settings.maxContactConstraints = 256u;
    PhysicsWorld world(settings, nullptr);
    EXPECT_EQ(world.GetActiveBackend(), PhysicsBackend::Box3D);

    // Static ground box at y = -1 (Box3D supports Box, Sphere, Capsule shapes cleanly).
    BoxShapeDef groundBox{};
    groundBox.halfExtents = Vector3(50.0f, 1.0f, 50.0f);
    BodySettings groundSettings{};
    groundSettings.shape = world.CreateShape(groundBox);
    groundSettings.motionType = MotionType::Static;
    groundSettings.layer = Layers::Static;
    groundSettings.position = WorldPosition::FromVector3(Vector3(0.0f, -1.0f, 0.0f));
    const BodyHandle groundBody = world.CreateBody(groundSettings);
    ASSERT_TRUE(groundBody.IsValid());

    VoronoiFractureDesc desc{};
    desc.boundsMin = Vector3(-0.5f, 0.0f, -0.5f);
    desc.boundsMax = Vector3(0.5f, 1.0f, 0.5f);
    desc.seedCount = 6u;
    desc.randomSeed = 9001u;
    desc.baseDamageThreshold = 40.0f;
    desc.bondStrengthPerArea = 80.0f;

    const GeometryCollectionAsset asset = BuildVoronoiBoxCollection(desc);
    Transform spawnTransform{};
    spawnTransform.position = WorldPosition::FromVector3(Vector3(0.0f, 4.0f, 0.0f));

    GeometryCollectionInstance instance;
    instance.Initialize(asset, spawnTransform, &world);

    const uint32 detached = instance.ApplyRadialStrain(Vector3(0.0f, 4.5f, 0.0f), 2.5f, 200.0f, 150.0f);
    ASSERT_GT(detached, 0u);

    std::vector<Transform> beforeStep;
    instance.SyncTransformsFromPhysics(beforeStep);

    for (int step = 0; step < 30; ++step)
        world.Step(1.0f / 60.0f);

    std::vector<Transform> afterStep;
    instance.SyncTransformsFromPhysics(afterStep);

    uint32 fallenDynamicCount = 0u;
    for (uint32 i = 0u; i < static_cast<uint32>(instance.GetRuntimePieces().size()); ++i)
    {
        if (instance.GetRuntimePieces()[i].state == FracturePieceState::DetachedDynamic)
        {
            EXPECT_TRUE(instance.GetRuntimePieces()[i].body.IsValid());
            if (afterStep[i].position.Y < beforeStep[i].position.Y - 0.5)
                ++fallenDynamicCount;
        }
    }
    EXPECT_EQ(fallenDynamicCount, detached);

    instance.Shutdown();
    world.DestroyBody(groundBody);
    world.DestroyShape(groundSettings.shape);
}

} // namespace

int main(int argc, char** argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
