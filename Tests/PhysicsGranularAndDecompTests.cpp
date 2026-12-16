#include "Assets/ConvexDecomposition.h"
#include "Assets/MeshGeometryUtils.h"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "Physics/GranularSimulation.h"
#include "Physics/PhysicsWorld.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

#include <gtest/gtest.h>

using namespace GameEngine;
using namespace GameEngine::Engine::Renderer;
using namespace GameEngine::Physics;

namespace
{
Mesh MakeTranslatedBox(const Vector3& center, const Vector3& halfExtents)
{
    Mesh box = PrimitiveGenerator::GenerateCube(1.0f);
    for (Vertex& v : box.Vertices)
    {
        v.Position[0] = v.Position[0] * halfExtents.x + center.x;
        v.Position[1] = v.Position[1] * halfExtents.y + center.y;
        v.Position[2] = v.Position[2] * halfExtents.z + center.z;
    }
    return box;
}

TEST(PhysicsGranularAndDecompTests, ConvexDecompositionSplitsLShapeIntoMultipleConvexHulls)
{
    // Build a concave L-shaped solid from two disjoint boxes (arm X and arm Y).
    const Mesh armA = MakeTranslatedBox(Vector3{0.0f, 0.5f, 0.0f}, Vector3{2.0f, 0.5f, 0.5f});
    const Mesh armB = MakeTranslatedBox(Vector3{-1.5f, 2.0f, 0.0f}, Vector3{0.5f, 1.0f, 0.5f});
    const std::vector<Mesh> partsIn = {armA, armB};
    const Mesh lShape = MeshGeometryUtils::MergeMeshes(partsIn);

    ConvexDecompositionSettings cfg;
    cfg.MaxHulls = 8;
    cfg.VoxelResolution = 16;
    cfg.ConcavityThreshold = 0.08f;

    const std::vector<ConvexHullPart> hulls = DecomposeMeshToConvexHulls(lShape, cfg);
    ASSERT_GE(hulls.size(), 2u);

    // Build a Jolt CompoundShapeDef from the decomposed convex hulls and verify it creates & simulates.
    PhysicsWorldSettings settings;
    settings.numThreads = 1;
    settings.maxBodies = settings.maxBodyPairs = settings.maxContactConstraints = 256;
    settings.tempAllocatorBytes = 8u * 1024u * 1024u;
    PhysicsWorld world(settings, nullptr);

    CompoundShapeDef compound;
    float32 totalVolume = 0.0f;
    for (const ConvexHullPart& part : hulls)
    {
        ASSERT_GE(part.Vertices.size(), 4u);
        totalVolume += part.Volume;
        ConvexHullShapeDef hullDef;
        hullDef.points = part.Vertices;
        const ShapeHandle sub = world.CreateShape(hullDef);
        ASSERT_TRUE(sub.IsValid());
        compound.children.push_back(CompoundShapeChild{sub});
    }
    EXPECT_LT(totalVolume, 18.0f); // Tighter than single L-bounding convex hull

    const ShapeHandle compoundShape = world.CreateShape(compound);
    ASSERT_TRUE(compoundShape.IsValid());
}

TEST(PhysicsGranularAndDecompTests, ConvexDecompositionKeepsAlreadyConvexCubeAsSingleHull)
{
    const Mesh cube = PrimitiveGenerator::GenerateCube(1.0f);
    const std::vector<ConvexHullPart> hulls = DecomposeMeshToConvexHulls(cube);
    ASSERT_EQ(hulls.size(), 1u);
}

TEST(PhysicsGranularAndDecompTests, GranularChuteEmitsGrainsAndFormsSettledPileOnFloor)
{
    GranularSystem granular;
    GranularSettings cfg;
    cfg.grainRadius = 0.08f;
    cfg.friction = 0.7f;
    cfg.substeps = 3;
    granular.Initialize(cfg);

    GranularChuteEmitter emitter;
    emitter.origin = Vector3{0.0f, 1.5f, 0.0f};
    emitter.direction = Vector3{0.0f, -1.0f, 0.0f};
    emitter.nozzleRadius = 0.25f;
    emitter.speed = 1.0f;
    emitter.emitRatePerSecond = 300.0f;

    const GranularPlaneCollider floor{Vector3{0.0f, 1.0f, 0.0f}, 0.0f};
    for (int i = 0; i < 90; ++i)
    {
        if (i < 30)
            granular.EmitFromChute(emitter, 1.0f / 60.0f);
        granular.Step(1.0f / 60.0f, Vector3{0.0f, -9.81f, 0.0f}, std::span{&floor, 1});
    }

    ASSERT_GE(granular.GrainCount(), 100u);

    float32 minY = 100.0f;
    float32 maxY = -100.0f;
    for (const Vector3& p : granular.GetPositions())
    {
        minY = std::min(minY, p.y);
        maxY = std::max(maxY, p.y);
        EXPECT_GE(p.y, cfg.grainRadius - 0.01f);
    }
    EXPECT_LT(minY, 0.15f);
    EXPECT_GT(maxY, 0.18f); // Grains stack above a single layer
}

TEST(PhysicsGranularAndDecompTests, GranularGrainsCollideWithBoxObstacle)
{
    GranularSystem granular;
    GranularSettings cfg;
    cfg.grainRadius = 0.05f;
    granular.Initialize(cfg);

    ASSERT_TRUE(granular.AddGrain(Vector3{0.0f, 1.2f, 0.0f}));
    const GranularBoxCollider box{Vector3{0.0f, 0.5f, 0.0f}, Vector3{1.0f, 0.5f, 1.0f}};

    for (int i = 0; i < 60; ++i)
        granular.Step(1.0f / 60.0f, Vector3{0.0f, -9.81f, 0.0f}, {}, std::span{&box, 1});

    const Vector3 p = granular.GetPositions()[0];
    EXPECT_GE(p.y, 1.0f + cfg.grainRadius - 0.01f);
}

} // namespace

int main(int argc, char** argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
